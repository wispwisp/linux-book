#!/bin/sh
# Build a small ext4 image in build/fs.img without root:
# mke2fs -d copies a prepared directory tree into the new file system.
set -eu
cd "$(dirname "$0")"
B=build
T=$B/tree
rm -rf "$T" "$B/fs.img"
mkdir -p "$T/etc" "$T/data" "$T/many"

printf 'myhost\n' > "$T/etc/hostname"
# 300000 bytes of a repeating pattern: one contiguous run of blocks
yes 'ext4 data block' | head -c 300000 > "$T/data/big"
# A sparse file: 4 KiB of data every 8 KiB, 12 pieces -> 12 extents
i=0
while [ $i -lt 12 ]; do
    printf 'piece %02d\n' $i | dd of="$T/data/sparse" bs=4096 seek=$((i * 2)) \
        conv=notrunc status=none
    i=$((i + 1))
done
# A directory with many names: more than one block of entries
i=0
while [ $i -lt 300 ]; do
    : > "$T/many/file-with-a-long-name-$i"
    i=$((i + 1))
done
ln -s etc/hostname "$T/link"
# Same timestamps on every run
find "$T" -exec touch -h -d @1798200000 {} +

# Fixed UUID, hash seed and time make the image the same on every run.
export E2FSPROGS_FAKE_TIME=1798200000
truncate -s 320M "$B/fs.img"
mke2fs -q -t ext4 -L demo -U 3b6c1e64-4b6e-4f0e-9a51-6b4f7f1a2c10 \
    -E hash_seed=5e2d7c1a-0b3f-4c8e-9d6a-2f1e0c9b8a70,root_owner=0:0 \
    -d "$T" "$B/fs.img"
# Rebuild directories as hashed trees (what the kernel does as they grow)
E2FSCK_TIME=1798200000 e2fsck -fyD "$B/fs.img" > /dev/null 2>&1 || [ $? -eq 1 ]
echo "$B/fs.img"
