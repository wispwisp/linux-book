#!/usr/bin/env bash
# Idempotent setup: kernel sources, tags, cscope, apk.static.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
CACHE="$ROOT/.cache"
SRC="$CACHE/linux-source-7.0.0"
TARBALL=/usr/src/linux-source-7.0.0.tar.bz2
mkdir -p "$CACHE/tools"

if [ ! -f "$SRC/.extracted" ]; then
    echo "setup: extracting $TARBALL"
    rm -rf "$SRC" "$CACHE"/linux-extract.tmp
    mkdir "$CACHE/linux-extract.tmp"
    tar -xjf "$TARBALL" -C "$CACHE/linux-extract.tmp"
    d="$(find "$CACHE/linux-extract.tmp" -mindepth 1 -maxdepth 1 -type d | head -n1)"
    mv "$d" "$SRC"
    rmdir "$CACHE/linux-extract.tmp"
    touch "$SRC/.extracted"
fi

if [ ! -f "$SRC/tags" ]; then
    echo "setup: building ctags"
    rm -f "$SRC/tags.tmp"
    (cd "$SRC" && ctags -R -f tags.tmp --exclude=Documentation --exclude=tools --exclude=samples .)
    mv "$SRC/tags.tmp" "$SRC/tags"
fi
if [ ! -f "$SRC/cscope.out" ]; then
    echo "setup: building cscope"
    (cd "$SRC" && rm -f cs.tmp.* \
        && find kernel mm fs net ipc init block lib security drivers/base include arch/x86 \
            -name '*.[chS]' -print > cscope.files \
        && cscope -bqk -i cscope.files -f cs.tmp.out \
        && mv cs.tmp.out.in cscope.out.in && mv cs.tmp.out.po cscope.out.po && mv cs.tmp.out cscope.out)
fi

if [ ! -x "$CACHE/tools/apk.static" ]; then
    echo "setup: fetching apk.static"
    base=https://dl-cdn.alpinelinux.org/alpine/latest-stable/main/x86_64
    tmp="$(mktemp -d)"
    trap 'rm -rf "$tmp"' EXIT
    pkg="$(curl -fsSL "$base/" | grep -o 'apk-tools-static-[0-9][^"]*\.apk' | sort -uV | tail -n1)"
    [ -n "$pkg" ] || { echo "setup: apk-tools-static not found in index" >&2; exit 1; }
    curl -fsSL -o "$tmp/pkg.apk" "$base/$pkg"
    # tar prints harmless "unknown extended header keyword" notices (exit 0); real errors fail the script
    tar -xzf "$tmp/pkg.apk" -C "$tmp" sbin/apk.static 2>/dev/null
    "$tmp/sbin/apk.static" --version >/dev/null
    install -m755 "$tmp/sbin/apk.static" "$CACHE/tools/apk.static"
fi
"$CACHE/tools/apk.static" --version
echo "setup: done"
