obj-m += mydriver.o
mydriver-y := entry.o ioctl.o mem.o hwbp.o

all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) modules

clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
