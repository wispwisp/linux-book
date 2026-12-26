#!/bin/sh
# Run dpkg on a private root directory as an ordinary user.
# Usage: ./dpkg-root.sh ROOT dpkg-arguments...
#   --root            install below ROOT, database in ROOT/var/lib/dpkg
#   --force-not-root  allow running without uid 0 (no chown possible)
#   --force-script-chrootless  run maintainer scripts without chroot(2),
#                     with DPKG_ROOT=ROOT in their environment
#   --no-force-unsafe-io  fsync files before rename even if a config file
#                     in /etc/dpkg/dpkg.cfg.d enables unsafe I/O
set -eu
R=$(realpath -m "$1")
shift
if [ ! -e "$R/var/lib/dpkg/status" ]; then
	mkdir -p "$R/var/lib/dpkg/info" "$R/var/lib/dpkg/updates" "$R/var/log"
	: > "$R/var/lib/dpkg/status"
fi
exec dpkg --root="$R" --log="$R/var/log/dpkg.log" \
	--force-not-root --force-script-chrootless --no-force-unsafe-io "$@"
