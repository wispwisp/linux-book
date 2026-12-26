#!/bin/sh
# Upgrade greet 1.0 -> 1.1 with dpkg while greet 1.0 is running, then look
# at the running process through /proc. Usage: ./live-upgrade.sh BUILD_DIR
set -eu
B=$(realpath "$1")
R=$B/root-live
rm -rf "$R" "$B/fifo"
./dpkg-root.sh "$R" --version > /dev/null
./fake-installed.sh "$R" libc6
./dpkg-root.sh "$R" -i "$B/greet_1.0_amd64.deb" > /dev/null

# greet --wait runs until its stdin (a FIFO) is closed by us.
# GREET_CONF points greet at the conffile inside the private root.
mkfifo "$B/fifo"
GREET_CONF="$R/etc/greet.conf" "$R/usr/bin/greet" --wait < "$B/fifo" > "$B/live.out" &
pid=$!
exec 3> "$B/fifo"
ino_old=$(stat -c %i "$R/usr/bin/greet")

./dpkg-root.sh "$R" --force-confnew -i "$B/greet_1.1_amd64.deb" > /dev/null

echo "inode of /usr/bin/greet: $ino_old -> $(stat -c %i "$R/usr/bin/greet")"
echo "running: $(head -1 "$B/live.out")"
echo "new:     $(GREET_CONF="$R/etc/greet.conf" "$R/usr/bin/greet")"
echo "/proc/PID/exe -> $(readlink /proc/$pid/exe | sed "s|$R||")"
grep -m1 'greet' /proc/$pid/maps | sed "s|$R||"
echo "find-deleted: $(./find-deleted.sh "$R" | sed "s|$R||" | cut -d' ' -f2-)"
exec 3>&-
wait $pid
rm -f "$B/fifo"
