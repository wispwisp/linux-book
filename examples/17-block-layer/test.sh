#!/bin/sh
# Checks the claims of chapter 17 that can be verified without root.
set -e
B=build
DATA=$B/data.bin

$B/blkwhere $DATA > $B/where.txt
grep -q 'queue limits' $B/where.txt
grep -q 'hardware queues' $B/where.txt || grep -q 'no mq/' $B/where.txt

# Sysfs of the disk that holds the test file.
DEV=$(sed -n 's/.* of \([a-z0-9]*\)$/\1/p; s/.*whole disk \([a-z0-9]*\)$/\1/p' $B/where.txt | head -1)
MAXKB=$(cat /sys/block/$DEV/queue/max_sectors_kb)

# 4 KiB O_DIRECT reads: one request per read, never merged.
$B/dio_read $DATA 4k 256 direct rand > $B/dio4k.txt
REQ=$(awk '/read requests/ {print $4}' $B/dio4k.txt)
[ "$REQ" -ge 256 ] || { echo "expected >= 256 requests, got $REQ"; exit 1; }

# 1 MiB O_DIRECT reads are split into max_sectors_kb pieces.
$B/dio_read $DATA 1M 16 direct > $B/dio1m.txt
REQ=$(awk '/read requests/ {print $4}' $B/dio1m.txt)
WANT=$((16 * 1024 / MAXKB))
[ "$REQ" -ge "$WANT" ] || { echo "expected >= $WANT requests, got $REQ"; exit 1; }

# Plugging: one io_submit of 32 adjacent reads merges, 32 single ones do not.
$B/aio_plug $DATA 32 single > $B/single.txt
$B/aio_plug $DATA 32 batch > $B/batch.txt
S=$(awk '{print $8}' $B/single.txt)
P=$(awk '{print $8}' $B/batch.txt)
[ "$P" -lt "$S" ] || { echo "plugged batch did not merge: $P vs $S"; exit 1; }

# The mini iostat finds the disk and prints one sample line.
$B/diskstat $DEV 200 1 | grep -q "^$DEV"

cat $B/where.txt $B/dio4k.txt $B/dio1m.txt $B/single.txt $B/batch.txt
echo "test: OK"
