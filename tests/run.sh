#!/usr/bin/env bash
# Test suite for the build pipeline. Run from anywhere.
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
FX="$ROOT/tests/fixtures"
export BUILD_DIR="$ROOT/build/test"
fails=0
ok()   { echo "PASS: $1"; }
fail() { echo "FAIL: $1"; fails=$((fails+1)); }

# 1. good quote passes
if python3 "$ROOT/scripts/verify_kernel_quotes.py" "$FX/part-1/good.md" >/dev/null 2>&1; then
    ok "verify_kernel_quotes accepts good.md"; else fail "verify_kernel_quotes accepts good.md"; fi

# 2. fake quote fails and names the line
out="$(python3 "$ROOT/scripts/verify_kernel_quotes.py" "$FX/part-1/fake_quote.md" 2>&1)"; rc=$?
if [ $rc -eq 1 ] && grep -q do_fork_magic <<<"$out"; then
    ok "verify_kernel_quotes rejects fake_quote.md"; else fail "verify_kernel_quotes rejects fake_quote.md (rc=$rc)"; fi

# 3. PDF of the good mini-book
rm -rf "$BUILD_DIR"
if "$ROOT/scripts/build-pdf.sh" --summary "$FX/SUMMARY.md" >"$ROOT/build-test.log" 2>&1 \
   && [ -s "$BUILD_DIR/linux-inside.pdf" ]; then ok "build-pdf good mini-book"
else fail "build-pdf good mini-book"; tail -20 "$ROOT/build-test.log"; fi
if ! grep -q '{{#include' "$BUILD_DIR/book.md" && grep -q 'hello.c' "$BUILD_DIR/book.md"; then
    ok "includes expanded"; else fail "includes expanded"; fi
if grep -q '\\part{Тест}' "$BUILD_DIR/book.md" && ! grep -q 'Черновик' "$BUILD_DIR/book.md"; then
    ok "part title emitted, draft skipped"; else fail "part title emitted, draft skipped"; fi
if grep -q 'stepcounter{chapter}' "$BUILD_DIR/book.md"; then
    ok "numbered draft keeps its chapter number"; else fail "numbered draft keeps its chapter number"; fi
if ! grep -q 'part-2/05-x.md' "$BUILD_DIR/book.tex"; then ok "chapter link not left as hyperlink"; else fail "chapter link not left as hyperlink"; fi
if grep -q '\\chapter\*{Предисловие}' "$BUILD_DIR/book.tex" && grep -q 'addcontentsline{toc}{chapter}{Предисловие}' "$BUILD_DIR/book.tex" \
   && grep -q '^\\chapter{Хорошая' "$BUILD_DIR/book.tex" && grep -q '^# a shell comment' "$BUILD_DIR/book.md"; then
    ok "affix chapter unnumbered (in TOC), numbered chapter stays numbered"; else fail "affix chapter unnumbered (in TOC), numbered chapter stays numbered"; fi
if grep -q 'breaklines' "$BUILD_DIR/book.tex"; then ok "code line breaking enabled"; else fail "code line breaking enabled"; fi
if command -v mutool >/dev/null; then
    # long 150-char line must be fully present and wrapped (not clipped)
    if mutool draw -F txt -o - "$BUILD_DIR/linux-inside.pdf" 2>/dev/null | tr -d '\n ' | grep -q 'ZZZZZZZZZZ'; then
        ok "long code line present in PDF"; else fail "long code line present in PDF"; fi
fi

if [ -f "$BUILD_DIR/book.log" ] && ! grep -q 'Overfull .hbox' "$BUILD_DIR/book.log"; then
    ok "no Overfull hbox (long code line wrapped)"; else fail "no Overfull hbox (long code line wrapped; book.log missing or has Overfull)"; grep 'Overfull .hbox' "$BUILD_DIR/book.log" 2>/dev/null | head -3; fi

if grep -q 'allowbreak' "$BUILD_DIR/book.tex" && grep -q 'CONFIG' "$BUILD_DIR/book.tex" \
   && ! grep -E 'Overfull .hbox \(([5-9]|[1-9][0-9])' "$BUILD_DIR/book.log" >/dev/null; then
    ok "long inline code wraps (no Overfull > 5pt)"; else fail "long inline code wraps (no Overfull > 5pt)"; grep 'Overfull .hbox' "$BUILD_DIR/book.log" | head -3; fi
if grep -qF 'hbox > 10pt' "$ROOT/scripts/build-pdf.sh"; then
    ok "build-pdf has Overfull guard"; else fail "build-pdf has Overfull guard"; fi

if grep -qF 'a\textless{}b\textgreater{}\textbar{}c\textquotedbl{}d\textquotesingle{}' "$BUILD_DIR/book.tex" \
   && grep -qF '\textasciitilde{}\^{}\%\$\#' "$BUILD_DIR/book.tex" \
   && grep -qF '\&\{\}\textbackslash{}' "$BUILD_DIR/book.tex" \
   && grep -qF '\textless{}\textless{}\ \textgreater{}\textgreater{}' "$BUILD_DIR/book.tex"; then
    ok "inline code specials escaped"; else fail "inline code specials escaped"; fi

# 3b. guard fails the build on a real overfull > 10pt and names the text
out="$(BUILD_DIR="$ROOT/build/test-over" "$ROOT/scripts/build-pdf.sh" --summary "$FX/SUMMARY-overfull.md" 2>&1)"; rc=$?
if [ $rc -ne 0 ] && grep -q 'Overfull .hbox > 10pt' <<<"$out" && grep -q 'lines [0-9]' <<<"$out" && grep -q 'text:' <<<"$out"; then
    ok "build-pdf fails on Overfull > 10pt with excerpt"; else fail "build-pdf fails on Overfull > 10pt with excerpt (rc=$rc)"; echo "$out" | tail -8; fi

# 3c. TOC with 5-digit pages and X.12.12 numbers does not overflow
out="$(BUILD_DIR="$ROOT/build/test-toc" "$ROOT/scripts/build-pdf.sh" --summary "$FX/SUMMARY-toc.md" 2>&1)"; rc=$?
if [ $rc -eq 0 ] && ! grep -q 'Overfull .hbox' "$ROOT/build/test-toc/book.log" \
   && grep -q 'subsection' "$ROOT/build/test-toc/book.tex" 2>/dev/null; then
    ok "TOC wide numbers/pages fit"; else fail "TOC wide numbers/pages fit (rc=$rc)"; echo "$out" | tail -8; fi

# 4. bad glyph fails
out="$(BUILD_DIR="$ROOT/build/test-bad" "$ROOT/scripts/build-pdf.sh" --summary "$FX/SUMMARY-bad-glyph.md" 2>&1)"; rc=$?
if [ $rc -ne 0 ] && grep -q "Missing character" <<<"$out"; then
    ok "build-pdf fails on missing glyph"; else fail "build-pdf fails on missing glyph (rc=$rc)"; fi

# 5. chapter_stats
out="$(python3 "$ROOT/scripts/chapter_stats.py" "$FX/part-1/good.md" 2>&1)"
if grep -q 'overview=' <<<"$out"; then ok "chapter_stats prints overview="; else fail "chapter_stats prints overview= ($out)"; fi
if python3 "$ROOT/scripts/chapter_stats.py" --require "$FX/part-1/good.md" >/dev/null 2>&1; then
    fail "chapter_stats --require rejects short chapter"; else ok "chapter_stats --require rejects short chapter"; fi

# 6. chapter_stats word counting ignores table rules and link URLs
out="$(python3 "$ROOT/scripts/chapter_stats.py" "$FX/part-1/stats.md" 2>&1)"
if grep -q '^words=9 ' <<<"$out"; then ok "chapter_stats counts words correctly"; else fail "chapter_stats counts words correctly ($out)"; fi

rm -f "$ROOT/build-test.log"
echo; [ $fails -eq 0 ] && echo "ALL PASSED" || echo "$fails FAILED"
exit $((fails>0))
