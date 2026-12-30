obj-m += bq25970_vayu.o

KDIR ?= /home/Ximi/vayu-mx-linux/linux-liquorix-7.1

all:
	$(MAKE) -C $(KDIR) M=$(PWD) ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- modules

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean
