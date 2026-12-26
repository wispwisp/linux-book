#!/bin/sh
# Run apt-get/apt-cache on a private root as an ordinary user.
# Usage: ./apt-root.sh ROOT REPO COMMAND [ARGS...]
#   COMMAND is apt-get or apt-cache. REPO is a directory made by mkrepo.sh;
#   if it has key.asc, apt checks InRelease with that key (signed-by),
#   otherwise the repository is marked [trusted=yes].
set -eu
here=$(dirname "$(realpath "$0")")
R=$(realpath -m "$1")
REPO=$(realpath "$2")
shift 2
cmd=$1
shift

mkdir -p "$R/etc/apt/apt.conf.d" "$R/etc/apt/preferences.d" \
	"$R/etc/apt/sources.list.d" "$R/var/lib/apt/lists/partial" \
	"$R/var/cache/apt/archives/partial" "$R/var/log/apt"
[ -e "$R/var/lib/dpkg/status" ] || "$here/dpkg-root.sh" "$R" --version > /dev/null

if [ -e "$REPO/key.asc" ]; then
	opt="signed-by=$REPO/key.asc"
else
	opt="trusted=yes"
fi
echo "deb [$opt] file:$REPO ./" > "$R/etc/apt/sources.list"

# Every path apt uses is moved below ROOT; dpkg is our wrapper.
cat > "$R/etc/apt/apt.conf" <<EOF
Dir "$R/";
Dir::State::status "$R/var/lib/dpkg/status";
Dir::Bin::dpkg "$here/dpkg-for-apt.sh";
Debug::NoLocking "true";
APT::Architecture "amd64";
APT::Architectures { "amd64"; };
Acquire::Languages "none";
APT::Sandbox::User "$(id -un)";
EOF
export APT_CONFIG="$R/etc/apt/apt.conf" BOOK_ROOT="$R"
exec "$cmd" "$@"
