#!/bin/sh
# Checks for chapter 00: the user-space program runs and reports the running
# kernel, and the module was built against the same kernel release.
set -eu
cd "$(dirname "$0")"

out="$(build/kver)"
echo "$out"
echo "$out" | grep -q '^headers: LINUX_VERSION_CODE = [0-9]* = [0-9]*\.[0-9]*\.[0-9]*$'
echo "$out" | grep -qx "kernel:  release = $(uname -r)"
echo "$out" | grep -qx 'kernel:  sysname = Linux'

# vermagic of the module must start with the release of the running kernel
vm="$(modinfo -F vermagic hello_mod.ko)"
echo "vermagic: $vm"
case "$vm" in
"$(uname -r) "*) ;;
*) echo "test: vermagic does not match uname -r" >&2; exit 1 ;;
esac
echo "test: OK"
