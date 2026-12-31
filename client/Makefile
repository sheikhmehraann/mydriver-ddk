CC ?= clang
CFLAGS ?= -O2 -Wall -Wextra -Werror -static

all: mydriver_cli

mydriver_cli: main.c ../include/mydriver_ioctl.h
	$(CC) $(CFLAGS) -o $@ main.c

clean:
	rm -f mydriver_cli
