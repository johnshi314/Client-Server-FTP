 # Student Name: John Shi
 # Student Network ID: jfs145
 # File Name: Makefile
 # Date Created: December 2, 2025 
 #
 # Description: This Makefile is used to compile and link the source files 
 # for proj5. It defines compilation rules for C source files, sets compiler and linker flags, 
 # and provides targets to build proj5, clean object files, and remove all 
 # build artifacts. 

CFLAGS=-g -Wall -Werror

TARGETS= proj5 proj5d

all: $(TARGETS)

clean:
	rm -f $(TARGETS) 
	rm -rf *.dSYM

distclean: clean
