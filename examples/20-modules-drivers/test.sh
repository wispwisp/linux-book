#!/bin/sh
# Checks the claims of chapter 20 that can be verified without root.
# Modules are only built (make all), never loaded.
set -e
B=build

# ioctlnum: the _IOC() encoding of our commands and of well-known ones.
$B/ioctlnum > $B/ioctlnum.txt
grep -q '^MEMBUF_IOC_GET_STATS   0x80304d01  dir read ' $B/ioctlnum.txt
grep -q '^MEMBUF_IOC_SET_LIMIT   0x40044d02  dir write' $B/ioctlnum.txt
grep -q '^TCGETS                 0x00005401  dir none ' $B/ioctlnum.txt

# devinfo: /dev/null is char 1:3 of the "mem" class, a virtual device.
$B/devinfo /dev/null > $B/devinfo.txt
grep -q '^/dev/null: char 1:3$' $B/devinfo.txt
grep -q '^sysfs      /sys/devices/virtual/mem/null$' $B/devinfo.txt
grep -q '^subsystem  mem$' $B/devinfo.txt
grep -q 'uevent: DEVNAME=null' $B/devinfo.txt

# An ioctl the driver does not know ends with ENOTTY (errno 25):
# /dev/null has no unlocked_ioctl, a regular file has no such command.
if $B/membufctl stats /dev/null 2> $B/enotty.txt; then
	echo "ioctl on /dev/null unexpectedly succeeded"; exit 1
fi
grep -q 'errno 25' $B/enotty.txt
touch $B/regular
if $B/membufctl clear $B/regular 2> $B/enotty2.txt; then
	echo "ioctl on a regular file unexpectedly succeeded"; exit 1
fi
grep -q 'errno 25' $B/enotty2.txt

# modinfo: modpost recorded the dependency and the parameters.
if [ -f hellouser.ko ]; then
	modinfo -F depends hellouser.ko | grep -qx hello
	modinfo -F parm hello.ko | grep -q '^whom:Whom to greet (charp)$'
	modinfo -F alias platdrv.ko | grep -qx 'platform:platdemo'
	modinfo -F parm membuf.ko | grep -q '^ndevs:'
fi

echo "chapter 20 tests: OK"
