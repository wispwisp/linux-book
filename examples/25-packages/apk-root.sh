#!/bin/sh
# Run the static apk on a private root as an ordinary user.
# Usage: ./apk-root.sh ROOT REPO_INDEX APPLET [ARGS...]
#   --usermode    (with --initdb) a database for an ordinary user:
#                 no chown, no root required
#   --no-scripts  (add, del, upgrade, fix) do not run package scripts: apk
#                 runs them in new user and mount namespaces (unshare) and
#                 chroot()s into ROOT; an ordinary user cannot create
#                 namespaces in this container
#   --no-network  never touch the network; the repository is a local file
set -eu
here=$(dirname "$(realpath "$0")")
APK=$(realpath "$here/../../.cache/tools/apk.static")
R=$(realpath -m "$1")
IDX=$(realpath "$2")
shift 2
if [ ! -d "$R/lib/apk/db" ]; then
	mkdir -p "$R/etc/apk/keys"
	cp "$(dirname "$(dirname "$IDX")")/book.rsa.pub" "$R/etc/apk/keys/"
	"$APK" --root "$R" --usermode --initdb add > /dev/null
fi
applet=$1
shift
case "$applet" in
add|del|upgrade|fix) set -- --no-scripts "$@";;
esac
exec "$APK" --root "$R" --no-network --no-cache --repository "$IDX" \
	"$applet" "$@"
