CC ?= clang
CFLAGS ?= -O2 -Wall -Wextra -Werror -static

all: mydriver_cli libforgex_shim.so

mydriver_cli: main.c ../include/mydriver_ioctl.h
	$(CC) $(CFLAGS) -o $@ main.c

libforgex_shim.so: forgex_shim.c ../include/mydriver_ioctl.h
	$(CC) -O2 -Wall -Wextra -Werror -fPIC -shared -o $@ forgex_shim.c -ldl -lpthread

clean:
	rm -f mydriver_cli libforgex_shim.so
