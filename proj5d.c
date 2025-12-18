/*
 * Student Name: John Shi
 * Student Network ID: jfs145
 * File Name: proj5d.c 
 * Date Created: November 13, 2025 
 *
 * Description: This file contains the source code for the server side of project 5 for CSDS 325.
 * It implements a simple file-repository server that listens for TCP control
 * connections and services a line oriented protocol used by the proj5 client.
 * 
 * The server accepts command line options to set the listening port and repository directory
 * and supports the control commands: HELLO, LIST [pattern], FETCH <remote>, 
 * STORE <remote> <size>, DELETE <remote>, RENAME <old> <new>, INFO <remote>, 
 * READ <remote>, and QUIT.
 */

 /* proj5d.c (SERVER)
   ./proj5d -p 9000 -d repo
*/

#include <netdb.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <dirent.h>
#include <unistd.h>
#include <fcntl.h>
#include <stdarg.h>
#include <limits.h>

/* Buffer and size constants */
#define MAXLINE 4096
#define PAT_MAX 1024
#define CMD_MAX 64
#define DATA_BUFSIZE 8192
#define DEFAULT_PERMS 0666
#define PATHBUF (PATH_MAX * 2)

/* Network constants */
#define PROTOCOL "tcp"
#define DATA_BACKLOG 1
#define LISTEN_BACKLOG 16
#define NAMES_INIT_CAP 64

/* Return codes */
#define SUCCESS 0
#define FAILURE -1

/* Protocol strings */
#define CMD_HELLO "HELLO"
#define CMD_LIST "LIST"
#define CMD_FETCH "FETCH"
#define CMD_READ "READ"
#define CMD_STORE "STORE"
#define CMD_DELETE "DELETE"
#define CMD_RENAME "RENAME"
#define CMD_INFO "INFO"
#define CMD_QUIT "QUIT"

/* Response prefixes */
#define RESP_OK "OK"
#define RESP_ERR "ERR"
#define RESP_DPORT "DPORT"
#define RESP_OK_DONE "OK DONE"
#define RESP_OK_INFO "OK INFO"

/* Error codes */
#define ERR_SYNTAX 1
#define ERR_NOT_FOUND 2
#define ERR_SYSTEM 3
#define ERR_TRANSFER 4
#define ERR_UNKNOWN_CMD 5

/* Global protocol number */
static int g_proto = 0;

/* Logging functions */
static void log_send(const char *msg) { 
    printf("S -> C: %s", msg); 
    fflush(stdout); 
}

static void log_recv(const char *msg) { 
    printf("C -> S: %s", msg); 
    fflush(stdout); 
}

/* Send formatted line to client */
static void send_line(int fd, const char *fmt, ...) {
    char buf[MAXLINE];
    va_list ap;
    size_t len;
    
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    
    len = strlen(buf);
    if (len == 0 || buf[len - 1] != '\n') {
        if (len + 1 < sizeof(buf)) {
            buf[len] = '\n';
            buf[len + 1] = '\0';
            len++;
        }
    }
    
    ssize_t written = write(fd, buf, len);
    (void)written;
    log_send(buf);
}

/* Read one line from client */
static ssize_t read_line(int fd, char *out, size_t max) {
    size_t pos = 0;
    
    while (pos + 1 < max) {
        char c;
        ssize_t r = read(fd, &c, 1);
        
        if (r <= 0) {
            if (pos == 0) {
                return r;
            }
            break;
        }
        
        out[pos++] = c;
        if (c == '\n') {
            break;
        }
    }
    
    out[pos] = '\0';
    if (pos > 0) {
        log_recv(out);
    }
    
    return pos;
}

/* Create passive data socket and return port */
static int open_passive_data_socket(int *port_out) {
    int sock;
    struct sockaddr_in sa;
    struct sockaddr_in bound;
    socklen_t len;
    
    sock = socket(AF_INET, SOCK_STREAM, g_proto);
    if (sock < 0) {
        return FAILURE;
    }
    
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = INADDR_ANY;
    sa.sin_port = 0; 
    
    if (bind(sock, (struct sockaddr*)&sa, sizeof(sa)) < 0) {
        close(sock);
        return FAILURE;
    }
    
    if (listen(sock, DATA_BACKLOG) < 0) {
        close(sock);
        return FAILURE;
    }
    
    len = sizeof(bound);
    if (getsockname(sock, (struct sockaddr*)&bound, &len) < 0) {
        close(sock);
        return FAILURE;
    }
    
    *port_out = ntohs(bound.sin_port);
    return sock;
}

/* Accept connection on passive data socket */
static int accept_data_conn(int passive_sock) {
    struct sockaddr_in cli;
    socklen_t cli_len = sizeof(cli);
    return accept(passive_sock, (struct sockaddr*)&cli, &cli_len);
}

/* Send file over data connection */
static int send_file_via_data(int passive, const char *path) {
    int data_sock = -1;
    int fd = -1;
    char buf[DATA_BUFSIZE];
    ssize_t bytes_read;
    int result = FAILURE;
    
    data_sock = accept_data_conn(passive);
    if (data_sock < 0) {
        return FAILURE;
    }
    
    fd = open(path, O_RDONLY);
    if (fd < 0) {
        close(data_sock);
        return FAILURE;
    }
    
    while ((bytes_read = read(fd, buf, sizeof(buf))) > 0) {
        ssize_t written = write(data_sock, buf, bytes_read);
        if (written <= 0) {
            close(fd);
            close(data_sock);
            return FAILURE;
        }
    }
    
    if (bytes_read == 0) {
        result = SUCCESS;
    }
    
    close(fd);
    close(data_sock);
    return result;
}

/* Receive file over data connection */
static int recv_file_via_data(int passive, const char *path, size_t expected) {
    int data_sock = -1;
    int fd = -1;
    size_t got = 0;
    char buf[DATA_BUFSIZE];
    int result = FAILURE;
    
    data_sock = accept_data_conn(passive);
    if (data_sock < 0) {
        return FAILURE;
    }
    
    fd = open(path, O_CREAT | O_TRUNC | O_WRONLY, DEFAULT_PERMS);
    if (fd < 0) {
        close(data_sock);
        return FAILURE;
    }
    
    while (got < expected) {
        ssize_t to_read = (expected - got) < (ssize_t)sizeof(buf) 
                          ? (expected - got) 
                          : (ssize_t)sizeof(buf);
        ssize_t bytes_read = read(data_sock, buf, to_read);
        
        if (bytes_read <= 0) {
            close(fd);
            close(data_sock);
            return FAILURE;
        }
        
        ssize_t written = write(fd, buf, bytes_read);
        if (written != bytes_read) {
            close(fd);
            close(data_sock);
            return FAILURE;
        }
        
        got += bytes_read;
    }
    
    result = SUCCESS;
    close(fd);
    close(data_sock);
    return result;
}

/* Count lines in a file */
static int count_file_lines(const char *path) {
    int fd;
    int line_count = 0;
    char buf[DATA_BUFSIZE];
    ssize_t bytes_read;
    
    fd = open(path, O_RDONLY);
    if (fd < 0) {
        return 0;
    }
    
    while ((bytes_read = read(fd, buf, sizeof(buf))) > 0) {
        for (ssize_t i = 0; i < bytes_read; i++) {
            if (buf[i] == '\n') {
                line_count++;
            }
        }
    }
    
    close(fd);
    return line_count;
}

/* Build full path from repo and filename */
static void build_full_path(char *dest, size_t dest_size, const char *repo, const char *fname) {
    snprintf(dest, dest_size, "%s/%s", repo, fname);
}

/* Handle HELLO command */
static void handle_hello(int cfd) {
    send_line(cfd, "%s READY proj5d", RESP_OK);
}

/* Handle LIST command */
static void handle_list(int cfd, const char *repo, const char *pattern) {
    DIR *dir;
    struct dirent *ent;
    char **names = NULL;
    size_t cap = 0, cnt = 0;
    
    dir = opendir(repo);
    if (!dir) {
        send_line(cfd, "%s %d cannot open repo", RESP_ERR, ERR_SYSTEM);
        return;
    }
    
    /* Collect matching files */
    while ((ent = readdir(dir)) != NULL) {
        char fullpath[PATH_MAX];
        struct stat st;
        
        build_full_path(fullpath, sizeof(fullpath), repo, ent->d_name);
        
        if (stat(fullpath, &st) != 0 || !S_ISREG(st.st_mode)) {
            continue;
        }
        
        /* Check pattern match */
        if (pattern[0] && strncmp(ent->d_name, pattern, strlen(pattern)) != 0) {
            continue;
        }
        
        /* Expand array if needed */
        if (cnt + 1 >= cap) {
            cap = cap ? cap * 2 : NAMES_INIT_CAP;
            names = realloc(names, cap * sizeof(char*));
            if (!names) {
                closedir(dir);
                send_line(cfd, "%s %d memory allocation failed", RESP_ERR, ERR_SYSTEM);
                return;
            }
        }
        
        names[cnt++] = strdup(ent->d_name);
    }
    
    closedir(dir);
    
    /* Send results */
    send_line(cfd, "%s %zu", RESP_OK, cnt);
    
    for (size_t i = 0; i < cnt; i++) {
        char full[PATHBUF];
        struct stat st;
        
        build_full_path(full, sizeof(full), repo, names[i]);
        
        if (stat(full, &st) == 0) {
            send_line(cfd, "F %s %zu %ld", names[i], (size_t)st.st_size, (long)st.st_mtime);
        } else {
            send_line(cfd, "F %s - -", names[i]);
        }
        
        free(names[i]);
    }
    
    free(names);
    send_line(cfd, RESP_OK_DONE);
}

/* Handle FETCH command */
static void handle_fetch(int cfd, const char *repo, const char *fname) {
    char full[PATHBUF];
    struct stat st;
    int passive_sock, pport;
    
    build_full_path(full, sizeof(full), repo, fname);
    
    if (stat(full, &st) < 0) {
        send_line(cfd, "%s %d file not found", RESP_ERR, ERR_NOT_FOUND);
        return;
    }
    
    passive_sock = open_passive_data_socket(&pport);
    if (passive_sock < 0) {
        send_line(cfd, "%s %d cannot open data socket", RESP_ERR, ERR_SYSTEM);
        return;
    }
    
    send_line(cfd, "%s %d", RESP_DPORT, pport);
    
    if (send_file_via_data(passive_sock, full) < 0) {
        close(passive_sock);
        send_line(cfd, "%s %d transfer failed", RESP_ERR, ERR_TRANSFER);
        return;
    }
    
    close(passive_sock);
    send_line(cfd, "%s %zu", RESP_OK, (size_t)st.st_size);
}

/* Handle READ command */
static void handle_read(int cfd, const char *repo, const char *fname) {
    /* READ is identical to FETCH in functionality */
    handle_fetch(cfd, repo, fname);
}

/* Handle STORE command */
static void handle_store(int cfd, const char *repo, const char *fname, size_t size) {
    char full[PATHBUF];
    int passive_sock, pport;
    
    passive_sock = open_passive_data_socket(&pport);
    if (passive_sock < 0) {
        send_line(cfd, "%s %d cannot open data socket", RESP_ERR, ERR_SYSTEM);
        return;
    }
    
    send_line(cfd, "%s %d", RESP_DPORT, pport);
    
    build_full_path(full, sizeof(full), repo, fname);
    
    if (recv_file_via_data(passive_sock, full, size) < 0) {
        close(passive_sock);
        send_line(cfd, "%s %d transfer failed", RESP_ERR, ERR_TRANSFER);
        return;
    }
    
    close(passive_sock);
    send_line(cfd, "%s STORED", RESP_OK);
}

/* Handle DELETE command */
static void handle_delete(int cfd, const char *repo, const char *fname) {
    char full[PATHBUF];
    
    build_full_path(full, sizeof(full), repo, fname);
    
    if (unlink(full) < 0) {
        send_line(cfd, "%s %d unlink failed", RESP_ERR, ERR_SYSTEM);
        return;
    }
    
    send_line(cfd, "%s DELETED", RESP_OK);
}

/* Handle RENAME command */
static void handle_rename(int cfd, const char *repo, const char *old_name, const char *new_name) {
    char old_path[PATHBUF], new_path[PATHBUF];
    
    build_full_path(old_path, sizeof(old_path), repo, old_name);
    build_full_path(new_path, sizeof(new_path), repo, new_name);
    
    if (rename(old_path, new_path) < 0) {
        send_line(cfd, "%s %d rename failed", RESP_ERR, ERR_SYSTEM);
        return;
    }
    
    send_line(cfd, "%s RENAMED", RESP_OK);
}

/* Handle INFO command */
static void handle_info(int cfd, const char *repo, const char *fname) {
    char full[PATHBUF];
    struct stat st;
    int line_count;
    
    build_full_path(full, sizeof(full), repo, fname);
    
    if (stat(full, &st) < 0) {
        send_line(cfd, "%s %d no such file", RESP_ERR, ERR_NOT_FOUND);
        return;
    }
    
    line_count = count_file_lines(full);
    
    /* Send info */
    send_line(cfd, RESP_OK_INFO);
    send_line(cfd, "File: %s", fname);
    send_line(cfd, "Size: %zu bytes", (size_t)st.st_size);
    send_line(cfd, "Lines: %d", line_count);
    send_line(cfd, "Permissions: %o", st.st_mode & 0777);
    send_line(cfd, "Owner UID: %d", st.st_uid);
    send_line(cfd, "Owner GID: %d", st.st_gid);
    send_line(cfd, "Inode: %lu", (unsigned long)st.st_ino);
    send_line(cfd, "Links: %lu", (unsigned long)st.st_nlink);
    send_line(cfd, "Created: %ld", (long)st.st_ctime);
    send_line(cfd, "Modified: %ld", (long)st.st_mtime);
    send_line(cfd, "Accessed: %ld", (long)st.st_atime);
    send_line(cfd, RESP_OK_DONE);
}

/* Main client handler */
static void handle_client(int cfd, const char *repo) {
    char line[MAXLINE];
    char cmd[CMD_MAX];
    ssize_t bytes_read;
    
    for (;;) {
        bytes_read = read_line(cfd, line, sizeof(line));
        if (bytes_read <= 0) {
            break;
        }
        
        /* Strip newline */
        if (bytes_read > 0 && line[bytes_read - 1] == '\n') {
            line[bytes_read - 1] = '\0';
        }
        
        /* Parse command */
        if (sscanf(line, "%63s", cmd) != 1) {
            send_line(cfd, "%s %d syntax error", RESP_ERR, ERR_SYNTAX);
            continue;
        }
        
        /* Dispatch command */
        if (strcmp(cmd, CMD_HELLO) == 0) {
            handle_hello(cfd);
        } else if (strcmp(cmd, CMD_LIST) == 0) {
            char pattern[PAT_MAX] = "";
            sscanf(line + strlen(CMD_LIST), "%1023s", pattern);
            handle_list(cfd, repo, pattern);
        } else if (strcmp(cmd, CMD_FETCH) == 0) {
            char fname[PAT_MAX];
            if (sscanf(line + strlen(CMD_FETCH), "%1023s", fname) != 1) {
                send_line(cfd, "%s %d usage: FETCH <remote> [<local>]", RESP_ERR, ERR_SYNTAX);
                continue;
            }
            handle_fetch(cfd, repo, fname);
        } else if (strcmp(cmd, CMD_READ) == 0) {
            char fname[PAT_MAX];
            if (sscanf(line + strlen(CMD_READ), "%1023s", fname) != 1) {
                send_line(cfd, "%s %d usage: READ <remote>", RESP_ERR, ERR_SYNTAX);
                continue;
            }
            handle_read(cfd, repo, fname);
        } else if (strcmp(cmd, CMD_STORE) == 0) {
            char fname[PAT_MAX];
            long long size;
            if (sscanf(line + strlen(CMD_STORE), "%1023s %lld", fname, &size) != 2) {
                send_line(cfd, "%s %d usage: STORE <local> [<remote>]", RESP_ERR, ERR_SYNTAX);
                continue;
            }
            if (size < 0) {
                send_line(cfd, "%s %d bad size", RESP_ERR, ERR_SYNTAX);
                continue;
            }
            handle_store(cfd, repo, fname, (size_t)size);
        } else if (strcmp(cmd, CMD_DELETE) == 0) {
            char fname[PAT_MAX];
            if (sscanf(line + strlen(CMD_DELETE), "%1023s", fname) != 1) {
                send_line(cfd, "%s %d usage: DELETE <remote>", RESP_ERR, ERR_SYNTAX);
                continue;
            }
            handle_delete(cfd, repo, fname);
        } else if (strcmp(cmd, CMD_RENAME) == 0) {
            char old_name[PAT_MAX], new_name[PAT_MAX];
            if (sscanf(line + strlen(CMD_RENAME), "%1023s %1023s", old_name, new_name) != 2) {
                send_line(cfd, "%s %d usage: RENAME <old> <new>", RESP_ERR, ERR_SYNTAX);
                continue;
            }
            handle_rename(cfd, repo, old_name, new_name);
        } else if (strcmp(cmd, CMD_INFO) == 0) {
            char fname[PAT_MAX];
            if (sscanf(line + strlen(CMD_INFO), "%1023s", fname) != 1) {
                send_line(cfd, "%s %d usage: INFO <remote>", RESP_ERR, ERR_SYNTAX);
                continue;
            }
            handle_info(cfd, repo, fname);
        } else if (strcmp(cmd, CMD_QUIT) == 0) {
            send_line(cfd, "%s BYE", RESP_OK);
            break;
        } else {
            send_line(cfd, "%s %d unknown command", RESP_ERR, ERR_UNKNOWN_CMD);
        }
    }
    
    close(cfd);
}

/* Format IP address for logging */
static void format_ip_address(char *dest, size_t dest_size, struct sockaddr_in *addr) {
    unsigned char *bytes = (unsigned char *)&addr->sin_addr.s_addr;
    snprintf(dest, dest_size, "%u.%u.%u.%u", bytes[0], bytes[1], bytes[2], bytes[3]);
}

int main(int argc, char **argv) {
    int port = 0;
    const char *repo = ".";
    int opt;
    struct protoent *protoinfo;
    int listen_sock;
    struct sockaddr_in sa;
    int reuse = 1;
    
    /* Parse command line arguments */
    while ((opt = getopt(argc, argv, "p:d:")) != -1) {
        if (opt == 'p') {
            port = atoi(optarg);
        } else if (opt == 'd') {
            repo = optarg;
        }
    }
    
    if (port <= 0) {
        fprintf(stderr, "Usage: %s -p <port> [-d <repo>]\n", argv[0]);
        exit(1);
    }
    
    /* Get protocol number */
    protoinfo = getprotobyname(PROTOCOL);
    if (!protoinfo) {
        fprintf(stderr, "cannot find protocol information for %s\n", PROTOCOL);
        exit(1);
    }
    g_proto = protoinfo->p_proto;
    
    /* Create listening socket */
    listen_sock = socket(AF_INET, SOCK_STREAM, g_proto);
    if (listen_sock < 0) {
        perror("socket");
        exit(1);
    }
    
    /* Set SO_REUSEADDR */
    if (setsockopt(listen_sock, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) < 0) {
        perror("setsockopt");
    }
    
    /* Bind to port */
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = INADDR_ANY;
    sa.sin_port = htons(port);
    
    if (bind(listen_sock, (struct sockaddr*)&sa, sizeof(sa)) < 0) {
        perror("bind");
        close(listen_sock);
        exit(1);
    }
    
    /* Listen for connections */
    if (listen(listen_sock, LISTEN_BACKLOG) < 0) {
        perror("listen");
        close(listen_sock);
        exit(1);
    }
    
    printf("Server listening on port %d, repo=%s\n", port, repo);
    
    /* Accept and handle clients */
    for (;;) {
        struct sockaddr_in cli;
        socklen_t cli_len = sizeof(cli);
        int client_fd;
        char ip[64];
        
        client_fd = accept(listen_sock, (struct sockaddr*)&cli, &cli_len);
        if (client_fd < 0) {
            perror("accept");
            continue;
        }
        
        format_ip_address(ip, sizeof(ip), &cli);
        printf("Accepted from %s:%d\n", ip, ntohs(cli.sin_port));
        
        handle_client(client_fd, repo);
        
        printf("Connection closed\n");
    }
    
    close(listen_sock);
    return 0;
}