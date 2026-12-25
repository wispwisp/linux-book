# Examples for chapter 02 "System boot".
# User-space programs go to build/; boot images are built from them.
CFLAGS ?= -O2 -Wall -Wextra -g
KSRC   ?= ../../.cache/linux-source-7.0.0
B      := build
PROGS  := $(B)/bzimage_info $(B)/cpio_ls $(B)/subreaper
# Programs that run as PID 1 inside the VM: static, no loader needed there.
STATIC := $(B)/init $(B)/switch_root
IMAGES := $(B)/initramfs.cpio $(B)/initramfs-sr.cpio $(B)/root.img

all: $(PROGS) $(STATIC) $(B)/gen_init_cpio $(IMAGES)

$(B)/%: %.c | $(B)
	$(CC) $(CFLAGS) -o $@ $<

$(STATIC): $(B)/%: %.c | $(B)
	$(CC) $(CFLAGS) -static -o $@ $<

# The kernel's own initramfs generator (usr/gen_init_cpio.c), built as is.
$(B)/gen_init_cpio: $(KSRC)/usr/gen_init_cpio.c | $(B)
	$(CC) -O2 -o $@ $<

$(B)/initramfs.cpio: initramfs.list $(B)/init $(B)/gen_init_cpio
	$(B)/gen_init_cpio $< > $@

$(B)/initramfs-sr.cpio: initramfs-sr.list $(B)/switch_root $(B)/gen_init_cpio
	$(B)/gen_init_cpio $< > $@

# A 32 MiB ext4 "disk" with our init as /sbin/init; mke2fs -d needs no root.
$(B)/root.img: $(B)/init
	rm -rf $(B)/rootfs $@
	mkdir -p $(B)/rootfs/sbin $(B)/rootfs/proc $(B)/rootfs/sys $(B)/rootfs/dev
	cp $(B)/init $(B)/rootfs/sbin/init
	mke2fs -q -t ext4 -L bookroot -E root_owner=0:0 -d $(B)/rootfs $@ 32M

$(B):
	mkdir -p $@

test: all
	./test.sh

clean:
	rm -rf $(B)

.PHONY: all test clean
