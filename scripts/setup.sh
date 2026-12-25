#!/usr/bin/env bash
# Idempotent setup: kernel sources, tags, cscope, apk.static.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
CACHE="$ROOT/.cache"
SRC="$CACHE/linux-source-7.0.0"
TARBALL=/usr/src/linux-source-7.0.0.tar.bz2
mkdir -p "$CACHE/tools"

if [ ! -f "$SRC/kernel/fork.c" ]; then
    echo "setup: extracting $TARBALL"
    tar -xjf "$TARBALL" -C "$CACHE"
    if [ ! -d "$SRC" ]; then
        d="$(find "$CACHE" -maxdepth 1 -type d -name 'linux-*' | head -n1)"
        mv "$d" "$SRC"
    fi
fi

if [ ! -f "$SRC/tags" ]; then
    echo "setup: building ctags"
    (cd "$SRC" && ctags -R --exclude=Documentation --exclude=tools --exclude=samples . ) || true
fi
if [ ! -f "$SRC/cscope.out" ]; then
    echo "setup: building cscope"
    (cd "$SRC" && find kernel mm fs net ipc init block lib security drivers/base include arch/x86 \
        \( -name '*.[chS]' \) -print > cscope.files && cscope -bqk -i cscope.files) || true
fi

if [ ! -x "$CACHE/tools/apk.static" ]; then
    echo "setup: fetching apk.static"
    base=https://dl-cdn.alpinelinux.org/alpine/latest-stable/main/x86_64
    tmp="$(mktemp -d)"
    pkg="$(curl -fsSL "$base/" | grep -o 'apk-tools-static-[0-9][^"]*\.apk' | sort -uV | tail -n1)"
    curl -fsSL -o "$tmp/pkg.apk" "$base/$pkg"
    tar -xzf "$tmp/pkg.apk" -C "$tmp" 2>/dev/null || true
    f="$(find "$tmp" -name apk.static | head -n1)"
    install -m755 "$f" "$CACHE/tools/apk.static"
    rm -rf "$tmp"
fi
"$CACHE/tools/apk.static" --version
echo "setup: done"
