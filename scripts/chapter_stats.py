#!/usr/bin/env python3
"""Chapter statistics.

Usage: chapter_stats.py [--require] [--text] FILE
  default : print `words=<N> labs=<M> overview=<yes|no>`
  --require: exit 1 if the chapter is below the minimum
             (00-*.md: words>=4000; others: words>=10000, labs>=3, overview)
  --text  : print prose only (no code blocks, no inline code), for spelling
"""
import os
import re
import sys


def prose(text):
    out, fence = [], None
    for line in text.split("\n"):
        m = re.match(r"^\s*(```+|~~~+)", line)
        if m:
            if fence is None:
                fence = m.group(1)[:3]
            elif m.group(1).startswith(fence):
                fence = None
            continue
        if fence is None and not line.strip().startswith("{{#"):
            out.append(re.sub(r"`[^`]*`", " ", line))
    return "\n".join(out)


def main():
    args = sys.argv[1:]
    require = "--require" in args
    as_text = "--text" in args
    files = [a for a in args if not a.startswith("--")]
    if len(files) != 1:
        sys.exit(__doc__)
    path = files[0]
    with open(path, encoding="utf-8") as f:
        raw = f.read()
    text = prose(raw)
    if as_text:
        print(text)
        return
    # drop link/image targets and bare URLs, then count tokens starting with a letter/digit
    counted = re.sub(r"\]\([^)]*\)", "]", text)
    counted = re.sub(r"https?://\S+", " ", counted)
    words = len(re.findall(r"\w[\w'-]*", counted))
    labs = len(re.findall(r"^###\s+Лабораторная работа", raw, re.M))
    overview = bool(re.search(r"^##\s+Общая картина\s*$", raw, re.M))
    print(f"words={words} labs={labs} overview={'yes' if overview else 'no'}")
    if require:
        if os.path.basename(path).startswith("00-"):
            bad = words < 4000
        else:
            bad = words < 10000 or labs < 3 or not overview
        sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
