#!/usr/bin/env bash
# Usage: check.sh [NN]
# Without NN: all non-draft chapters from src/SUMMARY.md and their examples
# (examples/<chapter file name without .md>/).
# Exit != 0 if steps 1-5 fail; spelling (step 6) only warns.
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
NN="${1:-}"
fail=0
mkdir -p build

# chapters (non-draft links in SUMMARY.md: numbered `- [..](..)` and affix `[..](..)`)
mapfile -t ALL < <(grep -oP '^\s*(?:[-*]\s*)?\[[^]]*\]\(\K[^)]+(?=\))' src/SUMMARY.md | sed 's|^|src/|')
CH=()
for f in "${ALL[@]}"; do
    b="$(basename "$f")"
    if [ -z "$NN" ] || [[ "$b" == "$NN"-* ]]; then CH+=("$f"); fi
done
if [ -n "$NN" ] && [ ${#CH[@]} -eq 0 ]; then
    echo "check: chapter $NN not found in src/SUMMARY.md" >&2; exit 1
fi

echo "== 1. kernel quotes"
if [ ${#CH[@]} -gt 0 ]; then
    python3 scripts/verify_kernel_quotes.py "${CH[@]}" || fail=1
fi

echo "== 2. examples"
# only examples of chapters active in SUMMARY.md (drafts/blocked chapters are skipped)
for f in "${CH[@]}"; do
    d="examples/$(basename "$f" .md)"
    [ -f "$d/Makefile" ] || continue
    make -C "$d" all && make -C "$d" test || fail=1
done

echo "== 3. chapter stats"
if [ -n "$NN" ]; then
    for f in "${CH[@]}"; do
        python3 scripts/chapter_stats.py --require "$f" || { echo "check: $f below minimum"; fail=1; }
        python3 scripts/chapter_stats.py "$f"
    done
fi

echo "== 4. site"
scripts/build-site.sh || fail=1
echo "== 5. pdf"
scripts/build-pdf.sh || fail=1

echo "== 6. spelling (warnings only)"
if command -v hunspell >/dev/null; then
    dicts=ru_RU
    hunspell -D </dev/null 2>&1 | grep -q 'en_US' && dicts=ru_RU,en_US
    touch pdf/dictionary.txt
    out="build/spelling-${NN:-all}.txt"
    : > "$out"
    for f in "${CH[@]}"; do
        python3 scripts/chapter_stats.py --text "$f" | LC_ALL=C.UTF-8 hunspell -i utf-8 -l -d "$dicts" -p pdf/dictionary.txt >> "$out" 2>/dev/null
    done
    sort -u "$out" -o "$out"
    echo "check: $(wc -l < "$out") unknown words, see $out"
fi

if [ $fail -ne 0 ]; then echo "check: FAILED"; exit 1; fi
echo "check: OK"
