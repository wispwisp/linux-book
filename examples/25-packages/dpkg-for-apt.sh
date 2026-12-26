#!/bin/sh
# apt runs this instead of dpkg (Dir::Bin::dpkg): same private root.
exec "$(dirname "$(realpath "$0")")/dpkg-root.sh" "$BOOK_ROOT" "$@"
