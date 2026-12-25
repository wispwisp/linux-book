#!/usr/bin/env bash
# Usage: build-pdf.sh [--summary PATH]
# Output: $BUILD_DIR/linux-inside.pdf (BUILD_DIR defaults to ./build)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SUMMARY="$ROOT/src/SUMMARY.md"
while [ $# -gt 0 ]; do
    case "$1" in
        --summary) SUMMARY="$(cd "$(dirname "$2")" && pwd)/$(basename "$2")"; shift 2 ;;
        *) echo "usage: $0 [--summary PATH]" >&2; exit 2 ;;
    esac
done
BUILD="${BUILD_DIR:-$ROOT/build}"
mkdir -p "$BUILD"

python3 "$ROOT/scripts/build_pdf.py" --summary "$SUMMARY" --out "$BUILD/book.md"

pandoc "$BUILD/book.md" \
    --from markdown+raw_tex-smart-yaml_metadata_block \
    --metadata-file "$ROOT/pdf/metadata.yaml" \
    --lua-filter "$ROOT/pdf/filter.lua" \
    --include-in-header "$ROOT/pdf/header.tex" \
    --pdf-engine xelatex \
    --top-level-division chapter \
    --highlight-style tango \
    --standalone \
    -o "$BUILD/book.tex"

cd "$BUILD"
for pass in 1 2; do
    if ! xelatex -interaction=nonstopmode -halt-on-error book.tex > xelatex.out 2>&1; then
        tail -n 40 xelatex.out >&2
        echo "build-pdf: xelatex failed (pass $pass)" >&2
        exit 1
    fi
done
if grep -q "Missing character" book.log; then
    grep "Missing character" book.log | sort -u >&2
    echo "build-pdf: FAILED: Missing character (glyph not in font), see above" >&2
    exit 1
fi
# Guard: text running past the right margin. Log line numbers refer to book.tex
# (chapter writers: grep the quoted text in src/).
over="$(awk '/^Overfull \\hbox \(/ { w=$3; gsub(/[(]/,"",w); if (w+0 > 10) { print; getline; print "    text: " substr($0,1,100) } }' book.log)"
if [ -n "$over" ]; then
    n="$(grep -c '^Overfull' <<<"$over")"
    echo "build-pdf: FAILED: $n Overfull \\hbox > 10pt (text runs past the right margin):" >&2
    sed 's/^/  /' <<<"$over" >&2
    echo "  (\"lines N--M\" are lines of $BUILD/book.tex, the text excerpt shows what to look for in src/)" >&2
    exit 1
fi
echo "build-pdf: Overfull \\hbox > 10pt: 0"
mv book.pdf linux-inside.pdf
echo "build-pdf: $BUILD/linux-inside.pdf"
