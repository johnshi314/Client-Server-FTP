/*
 * Student Name: John Shi
 * Student Network ID: jfs145
 * File Name: proj5.c 
 * Date Created: November 13, 2025 
 *
 * Description: This file contains the source code for the client side of project 5 for CSDS 325.
 * It implements a simple file repository client that connects to a proj5d server over TCP.
 * The client accepts command line options to specify the server host and port and provides an 
 * interactive command line interface. 
 * 
 * Supported commands include: HELLO, LIST [pattern], FETCH <remote> [<local>],
 * STORE <local> <remote>, DELETE <remote>, RENAME <old> <new>, INFO <remote>, 
 * READ <remote>, and QUIT.
 */

/* proj5.c (CLIENT)
   ./proj5 -h 127.0.0.1 -p 9000
   Current cmds:
     HELLO
     LIST [pattern]
     FETCH <remote> [<local>]
     STORE <local> <remote>
     DELETE <remote>
     RENAME <old> <new>
     INFO <remote>
     READ <remote>
     QUIT
*/

#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <fcntl.h>

/* Buffer and size constants */
#define MAXLINE 4096
#define HOST_MAX 256
#define PAT_MAX 1024
#define CMD_MAX 64
#define DATA_BUFSIZE 8192
#define DEFAULT_PERMS 0666

/* Protocol constants */
#define OK_PREFIX "OK"
#define OK_DONE "OK DONE"
#define OK_INFO "OK INFO"
#define DPORT_PREFIX "DPORT"
#define ERR_PREFIX "ERR"

/* Command strings */
#define CMD_HELLO "HELLO"
#define CMD_LIST "LIST"
#define CMD_FETCH "FETCH"
#define CMD_READ "READ"
#define CMD_STORE "STORE"
#define CMD_DELETE "DELETE"
#define CMD_RENAME "RENAME"
#define CMD_INFO "INFO"
#define CMD_QUIT "QUIT"

/* Return codes */
#define SUCCESS 0
#define FAILURE -1

/* Global connection state */
static int g_sock = -1; 
static char g_host[HOST_MAX] = "";  

/* Logging functions */
static void log_send(const char *msg) { 
    printf("C -> S: %s", msg); 
    fflush(stdout); 
}

static void log_recv(const char *msg) { 
    printf("S -> C: %s", msg); 
    fflush(stdout); 
}

/* Print valid commands */
static void print_usage(FILE *stream) {
    fprintf(stream, "Valid commands:\n");
    fprintf(stream, "  %-28s - Connect to server\n", "HELLO");
    fprintf(stream, "  %-28s - List files\n", "LIST [pattern]");
    fprintf(stream, "  %-28s - Download file\n", "FETCH <remote> [<local>]");
    fprintf(stream, "  %-28s - Upload file\n", "STORE <local> <remote>");
    fprintf(stream, "  %-28s - Delete file\n", "DELETE <remote>");
    fprintf(stream, "  %-28s - Rename file\n", "RENAME <old> <new>");
    fprintf(stream, "  %-28s - Get detailed file info\n", "INFO <remote>");
    fprintf(stream, "  %-28s - Display file contents\n", "READ <remote>");
    fprintf(stream, "  %-28s - Disconnect\n", "QUIT");
}

/* Establish TCP connection to host:port */
static int connect_host(const char *host, int port) {
    struct addrinfo hints, *res, *rp;
    char portstr[32];
    int sock = -1;
    
    snprintf(portstr, sizeof(portstr), "%d", port);
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    
    if (getaddrinfo(host, portstr, &hints, &res) != 0) {
        return FAILURE;
    }
    
    for (rp = res; rp != NULL; rp = rp->ai_next) {
        sock = socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
        if (sock < 0) {
            continue;
        }
        if (connect(sock, rp->ai_addr, rp->ai_addrlen) == 0) {
            break;
        }
        close(sock);
        sock = -1;
    }
    
    freeaddrinfo(res);
    return sock;
}

/* Read one line from file descriptor */
static ssize_t read_line_fd(int fd, char *buf, size_t max) {
    size_t pos = 0;
    
    while (pos + 1 < max) {
        char c;
        ssize_t bytes_read = read(fd, &c, 1);
        
        if (bytes_read == 0) {
            if (pos == 0) {
                return 0;
            }
            break;
        }
        if (bytes_read < 0) {
            return FAILURE;
        }
        
        buf[pos++] = c;
        if (c == '\n') {
            break;
        }
    }
    
    buf[pos] = '\0';
    if (pos > 0) {
        log_recv(buf);
    }
    return (ssize_t)pos;
}

/* Send formatted line to file descriptor */
static void send_line_fd(int fd, const char *fmt, ...) {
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
    
    write(fd, buf, len);
    log_send(buf);
}

/* Check if connected */
static int is_connected(void) {
    if (g_sock < 0) {
        printf("Not connected. Use HELLO first.\n");
        return 0;
    }
    return 1;
}

/* HELLO command - connect to server */
static int cmd_hello(const char *host, int port) {
    char line[MAXLINE];
    
    if (g_sock >= 0) {
        printf("Already connected. Use QUIT to disconnect first.\n");
        return FAILURE;
    }
    
    g_sock = connect_host(host, port);
    if (g_sock < 0) {
        perror("connect");
        return FAILURE;
    }
    
    strncpy(g_host, host, sizeof(g_host) - 1);
    g_host[sizeof(g_host) - 1] = '\0';
    
    send_line_fd(g_sock, CMD_HELLO);
    
    if (read_line_fd(g_sock, line, sizeof(line)) <= 0) {
        close(g_sock);
        g_sock = -1;
        return FAILURE;
    }
    
    printf("%s", line);
    return SUCCESS;
}

/* LIST command - list files on server */
static int cmd_list(const char *pattern) {
    char line[MAXLINE];
    int count = 0;
    
    if (!is_connected()) {
        return FAILURE;
    }
    
    if (pattern && pattern[0]) {
        send_line_fd(g_sock, "%s %s", CMD_LIST, pattern);
    } else {
        send_line_fd(g_sock, CMD_LIST);
    }
    
    if (read_line_fd(g_sock, line, sizeof(line)) <= 0) {
        return FAILURE;
    }
    
    if (sscanf(line, OK_PREFIX " %d", &count) != 1) {
        printf("LIST failed: %s", line);
        return FAILURE;
    }
    
    while (1) {
        if (read_line_fd(g_sock, line, sizeof(line)) <= 0) {
            break;
        }
        if (strncmp(line, OK_DONE, strlen(OK_DONE)) == 0) {
            break;
        }
        printf("%s", line);
    }
    
    return SUCCESS;
}

/* Transfer file over data connection */
static int transfer_file_download(int data_sock, int local_fd) {
    char buf[DATA_BUFSIZE];
    ssize_t bytes_read;
    
    while ((bytes_read = read(data_sock, buf, sizeof(buf))) > 0) {
        if (write(local_fd, buf, bytes_read) != bytes_read) {
            perror("write");
            return FAILURE;
        }
    }
    
    if (bytes_read < 0) {
        perror("read");
        return FAILURE;
    }
    
    return SUCCESS;
}

/* FETCH command - download file from server */
static int cmd_fetch(const char *remote, const char *outpath) {
    char line[MAXLINE];
    int dport;
    int data_sock = -1;
    int local_fd = -1;
    const char *local = outpath ? outpath : remote;
    int result = FAILURE;
    
    if (!is_connected()) {
        return FAILURE;
    }
    
    send_line_fd(g_sock, "%s %s", CMD_FETCH, remote);
    
    if (read_line_fd(g_sock, line, sizeof(line)) <= 0) {
        return FAILURE;
    }
    
    if (sscanf(line, DPORT_PREFIX " %d", &dport) != 1) {
        printf("FETCH failed: %s", line);
        return FAILURE;
    }
    
    data_sock = connect_host(g_host, dport);
    if (data_sock < 0) {
        perror("connect data");
        return FAILURE;
    }
    
    local_fd = open(local, O_CREAT | O_TRUNC | O_WRONLY, DEFAULT_PERMS);
    if (local_fd < 0) {
        perror("open");
        close(data_sock);
        return FAILURE;
    }
    
    if (transfer_file_download(data_sock, local_fd) == SUCCESS) {
        result = SUCCESS;
    }
    
    close(local_fd);
    close(data_sock);
    
    if (read_line_fd(g_sock, line, sizeof(line)) > 0) {
        printf("%s", line);
    }
    
    return result;
}

/* READ command - display file contents */
static int cmd_read(const char *remote) {
    char line[MAXLINE];
    char buf[DATA_BUFSIZE];
    int dport;
    int data_sock = -1;
    ssize_t bytes_read;
    
    if (!is_connected()) {
        return FAILURE;
    }
    
    send_line_fd(g_sock, "%s %s", CMD_READ, remote);
    
    if (read_line_fd(g_sock, line, sizeof(line)) <= 0) {
        return FAILURE;
    }
    
    if (sscanf(line, DPORT_PREFIX " %d", &dport) != 1) {
        printf("READ failed: %s", line);
        return FAILURE;
    }
    
    data_sock = connect_host(g_host, dport);
    if (data_sock < 0) {
        perror("connect data");
        return FAILURE;
    }
    
    while ((bytes_read = read(data_sock, buf, sizeof(buf))) > 0) {
        if (write(STDOUT_FILENO, buf, bytes_read) != bytes_read) {
            perror("write stdout");
            close(data_sock);
            return FAILURE;
        }
    }
    
    close(data_sock);
    
    if (read_line_fd(g_sock, line, sizeof(line)) > 0) {
        printf("%s", line);
    }
    
    return SUCCESS;
}

/* STORE command - upload file to server */
static int cmd_store(const char *localpath, const char *remotepath) {
    char line[MAXLINE];
    char buf[DATA_BUFSIZE];
    struct stat st;
    int dport;
    int data_sock = -1;
    int local_fd = -1;
    ssize_t bytes_read;
    int result = FAILURE;
    const char *remote = remotepath ? remotepath : localpath;
    
    if (!is_connected()) {
        return FAILURE;
    }
    
    if (stat(localpath, &st) < 0) {
        perror("stat");
        return FAILURE;
    }
    
    send_line_fd(g_sock, "%s %s %zu", CMD_STORE, remote, (size_t)st.st_size);
    
    if (read_line_fd(g_sock, line, sizeof(line)) <= 0) {
        return FAILURE;
    }
    
    if (sscanf(line, DPORT_PREFIX " %d", &dport) != 1) {
        printf("STORE failed: %s", line);
        return FAILURE;
    }
    
    data_sock = connect_host(g_host, dport);
    if (data_sock < 0) {
        perror("connect data");
        return FAILURE;
    }
    
    local_fd = open(localpath, O_RDONLY);
    if (local_fd < 0) {
        perror("open");
        close(data_sock);
        return FAILURE;
    }
    
    while ((bytes_read = read(local_fd, buf, sizeof(buf))) > 0) {
        ssize_t bytes_written = write(data_sock, buf, bytes_read);
        if (bytes_written != bytes_read) {
            perror("send");
            close(data_sock);
            close(local_fd);
            return FAILURE;
        }
    }
    
    if (bytes_read >= 0) {
        result = SUCCESS;
    } else {
        perror("read");
    }
    
    close(local_fd);
    close(data_sock);
    
    if (read_line_fd(g_sock, line, sizeof(line)) > 0) {
        printf("%s", line);
    }
    
    return result;
}

/* INFO command - get detailed file information */
static int cmd_info(const char *remote) {
    char line[MAXLINE];
    
    if (!is_connected()) {
        return FAILURE;
    }
    
    send_line_fd(g_sock, "%s %s", CMD_INFO, remote);
    
    if (read_line_fd(g_sock, line, sizeof(line)) <= 0) {
        return FAILURE;
    }
    
    if (strncmp(line, OK_INFO, strlen(OK_INFO)) == 0) {
        printf("%s", line);
        while (1) {
            if (read_line_fd(g_sock, line, sizeof(line)) <= 0) {
                break;
            }
            printf("%s", line);
            if (strncmp(line, OK_DONE, strlen(OK_DONE)) == 0) {
                break;
            }
        }
    } else {
        printf("%s", line);
    }
    
    return SUCCESS;
}

/* Simple command - sends command and receives single-line response */
static int cmd_simple(const char *cmdline) {
    char line[MAXLINE];
    
    if (!is_connected()) {
        return FAILURE;
    }
    
    send_line_fd(g_sock, "%s", cmdline);
    
    if (read_line_fd(g_sock, line, sizeof(line)) <= 0) {
        return FAILURE;
    }
    
    printf("%s", line);
    return SUCCESS;
}

/* QUIT command - disconnect from server */
static int cmd_quit(void) {
    char line[MAXLINE];
    
    if (g_sock < 0) {
        printf("Not connected.\n");
        return FAILURE;
    }
    
    send_line_fd(g_sock, CMD_QUIT);
    
    if (read_line_fd(g_sock, line, sizeof(line)) > 0) {
        printf("%s", line);
    }
    
    close(g_sock);
    g_sock = -1;
    
    return SUCCESS;
}

/* Parse and execute user command */
static int execute_command(char *input, const char *host, int port) {
    char cmd[CMD_MAX];
    
    if (sscanf(input, "%63s", cmd) != 1) {
        return SUCCESS;
    }
    
    if (strcasecmp(cmd, CMD_HELLO) == 0) {
        return cmd_hello(host, port);
    } else if (strcasecmp(cmd, CMD_LIST) == 0) {
        char pattern[PAT_MAX] = "";
        sscanf(input + strlen(CMD_LIST), "%1023s", pattern);
        return cmd_list(pattern[0] ? pattern : NULL);
    } else if (strcasecmp(cmd, CMD_FETCH) == 0) {
        char remote[PAT_MAX], local[PAT_MAX];
        int n = sscanf(input + strlen(CMD_FETCH), "%1023s %1023s", remote, local);
        if (n < 1) {
            /* Send incomplete command to server - let it handle the error */
            return cmd_simple(input);
        }
        return cmd_fetch(remote, n >= 2 ? local : NULL);
    } else if (strcasecmp(cmd, CMD_READ) == 0) {
        char remote[PAT_MAX];
        if (sscanf(input + strlen(CMD_READ), "%1023s", remote) != 1) {
            /* Send incomplete command to server - let it handle the error */
            return cmd_simple(input);
        }
        return cmd_read(remote);
    } else if (strcasecmp(cmd, CMD_STORE) == 0) {
        char local[PAT_MAX], remote[PAT_MAX];
        int n = sscanf(input + strlen(CMD_STORE), "%1023s %1023s", local, remote);
        if (n < 1) {
            /* Send incomplete command to server - let it handle the error */
            return cmd_simple(input);
        }
        return cmd_store(local, n >= 2 ? remote : NULL);
    } else if (strcasecmp(cmd, CMD_DELETE) == 0) {
        /* Always send to server, even if incomplete */
        return cmd_simple(input);
    } else if (strcasecmp(cmd, CMD_RENAME) == 0) {
        /* Always send to server, even if incomplete */
        return cmd_simple(input);
    } else if (strcasecmp(cmd, CMD_INFO) == 0) {
        char fname[PAT_MAX];
        if (sscanf(input + strlen(CMD_INFO), "%1023s", fname) != 1) {
            /* Send incomplete command to server - let it handle the error */
            return cmd_simple(input);
        }
        return cmd_info(fname);
    } else if (strcasecmp(cmd, CMD_QUIT) == 0) {
        cmd_quit();
        return FAILURE; /* Signal to exit main loop */
    } else {
        /* Unknown command - let the server handle it and return error */
        return cmd_simple(input);
    }
}

int main(int argc, char **argv) {
    const char *host = NULL;
    int port = 0;
    char input[MAXLINE];
    
    /* Parse command line arguments */
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "-h") == 0 && i + 1 < argc) {
            host = argv[++i];
            continue;
        }
        if (strcmp(argv[i], "-p") == 0 && i + 1 < argc) {
            port = atoi(argv[++i]);
            continue;
        }
    }
    
    if (!host || port == 0) {
        fprintf(stderr, "Usage: %s -h <host> -p <port>\n", argv[0]);
        print_usage(stderr);
        return 1;
    }
    
    printf("FTP Client ready. Type commands (start with HELLO to connect):\n");
    
    /* Main command loop */
    while (fgets(input, sizeof(input), stdin)) {
        size_t len = strlen(input);
        
        /* Remove newline */
        if (len > 0 && input[len - 1] == '\n') {
            input[len - 1] = '\0';
        }
        
        /* Skip empty lines */
        if (input[0] == '\0') {
            continue;
        }
        
        /* Execute command - break on QUIT */
        if (execute_command(input, host, port) == FAILURE) {
            char cmd[CMD_MAX];
            if (sscanf(input, "%63s", cmd) == 1 && strcasecmp(cmd, CMD_QUIT) == 0) {
                break;
            }
        }
    }
    
    /* Clean up if still connected */
    if (g_sock >= 0) {
        close(g_sock);
    }
    
    return 0;
}