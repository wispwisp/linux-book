#!/bin/sh
# Run rpm with a private database and a private root, as an ordinary user.
# Usage: ./rpm-root.sh ROOT rpm-arguments...
#   --dbpath      the rpm database lives in ROOT/var/lib/rpm
#   --noplugins   no "unshare" plugin (it needs namespaces for scriptlets)
#   --relocate    (install/upgrade only) put /usr and /etc below ROOT;
#                 --root ROOT would need chroot(2), that is, root
set -eu
R=$(realpath -m "$1")
shift
if [ ! -d "$R/var/lib/rpm" ]; then
	mkdir -p "$R/var/lib/rpm" "$R/usr" "$R/etc"
	rpm --dbpath "$R/var/lib/rpm" --initdb
fi
case "${1:-}" in
-i*|-U*|-F*)
	set -- --badreloc --relocate "/usr=$R/usr" --relocate "/etc=$R/etc" "$@";;
esac
exec rpm --dbpath "$R/var/lib/rpm" --noplugins "$@"
