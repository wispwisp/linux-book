#!/usr/bin/env python3
"""Assemble a single Markdown file for pandoc from an mdBook SUMMARY.md.

Handles part titles (# Part ...), draft chapters ([Title]()), affix
(prefix/suffix) chapters written without a list marker, which mdBook leaves
unnumbered, and mdBook {{#include}} directives (whole file, START:END ranges,
anchors).
"""
import argparse
import os
import re
import sys

INCLUDE_RE = re.compile(r"\{\{#include\s+([^}]+?)\s*\}\}")
LINK_RE = re.compile(r"\[([^\]]*)\]\(([^)]*)\)")
ANCHOR_LINE_RE = re.compile(r"ANCHOR(?:_END)?:\s*\S+")


def read_lines(path):
    with open(path, encoding="utf-8") as f:
        return f.read().split("\n")


def resolve_include(spec, base_dir):
    """Return the text for an include spec relative to base_dir."""
    parts = spec.split(":")
    path = os.path.normpath(os.path.join(base_dir, parts[0]))
    if not os.path.isfile(path):
        sys.exit(f"build_pdf: include not found: {path} (from {base_dir})")
    lines = read_lines(path)
    if lines and lines[-1] == "":
        lines.pop()
    rest = parts[1:]
    if not rest:
        selected = lines
    elif len(rest) == 1 and not rest[0].isdigit():
        name = rest[0]
        start = end = None
        for i, line in enumerate(lines):
            if re.search(r"ANCHOR:\s*" + re.escape(name) + r"\s*$", line):
                start = i + 1
            elif re.search(r"ANCHOR_END:\s*" + re.escape(name) + r"\s*$", line):
                end = i
        if start is None or end is None:
            sys.exit(f"build_pdf: anchor '{name}' not found in {path}")
        selected = lines[start:end]
    else:
        s = int(rest[0]) if rest[0] else 1
        e = int(rest[1]) if len(rest) > 1 and rest[1] else len(lines)
        selected = lines[max(s, 1) - 1:e]
    selected = [l for l in selected if not ANCHOR_LINE_RE.search(l)]
    return "\n".join(selected)


FENCE_RE = re.compile(r"^\s*(```+|~~~+)")
HEADING_RE = re.compile(r"^(#{1,6})\s+(.*?)\s*$")


def unnumber_headings(text):
    """Mark every ATX heading outside code blocks as {.unnumbered}.

    pandoc then emits \\chapter*/\\section* plus a TOC entry, so an mdBook
    affix chapter (e.g. the preface) does not consume a chapter number.
    """
    out, fence = [], None
    for line in text.split("\n"):
        m = FENCE_RE.match(line)
        if m:
            if fence is None:
                fence = m.group(1)[:3]
            elif m.group(1).startswith(fence):
                fence = None
        elif fence is None:
            h = HEADING_RE.match(line)
            if h and not h.group(2).endswith("}"):
                line = f"{h.group(1)} {h.group(2)} {{.unnumbered}}"
        out.append(line)
    return "\n".join(out)


def expand_includes(text, base_dir, depth=0):
    if depth > 8:
        sys.exit("build_pdf: include nesting too deep")

    def repl(m):
        spec = m.group(1)
        inc_dir = os.path.dirname(os.path.normpath(os.path.join(base_dir, spec.split(":")[0])))
        return expand_includes(resolve_include(spec, base_dir), inc_dir, depth + 1)

    return INCLUDE_RE.sub(repl, text)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--summary", default="src/SUMMARY.md")
    ap.add_argument("--out", default="build/book.md")
    args = ap.parse_args()

    summary = os.path.abspath(args.summary)
    root = os.path.dirname(summary)
    out = []
    seen_title = False
    for line in read_lines(summary):
        m = re.match(r"^#\s+(.+?)\s*$", line)
        if m and not seen_title:
            seen_title = True  # first H1 is the book title in mdBook
            continue
        if m:
            # LaTeX numbers parts itself ("Часть I"), drop the typed prefix
            title = re.sub(r"^Часть\s+[IVXLC0-9]+[.:]?\s*", "", m.group(1))
            for ch in "&%$#_{}":
                title = title.replace(ch, "\\" + ch)
            out.append("```{=latex}\n\\part{" + title + "}\n```\n")
            continue
        m = LINK_RE.search(line)
        if not m:
            continue
        target = m.group(2).strip()
        if not target:
            # draft chapter: mdBook still gives a numbered draft its number,
            # so keep the PDF chapter numbers in step with the site
            if re.match(r"^\s*[-*]\s", line):
                out.append("```{=latex}\n\\stepcounter{chapter}\n```\n")
            continue
        path = os.path.join(root, target)
        if not os.path.isfile(path):
            sys.exit(f"build_pdf: chapter not found: {path}")
        text = "\n".join(read_lines(path))
        text = expand_includes(text, os.path.dirname(path))
        if not re.match(r"^\s*[-*]\s", line):
            text = unnumber_headings(text)  # affix chapter: unnumbered in mdBook
        out.append(text.rstrip("\n") + "\n")

    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    with open(args.out, "w", encoding="utf-8") as f:
        f.write("\n".join(out))


if __name__ == "__main__":
    main()
