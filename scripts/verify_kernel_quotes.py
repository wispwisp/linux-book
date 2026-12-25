#!/usr/bin/env python3
"""Verify kernel quotes in Markdown chapters against linux-source-7.0.0.

A code block whose first line is `// linux: <path>` or `/* linux: <path> */`
is a quote. Every non-empty line after it, except `...`, `/* ... */` and
`// ...` placeholders, must occur (whitespace-normalised) in that file.
Exit 1 with the list of mismatches otherwise.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
KSRC = os.path.join(ROOT, ".cache", "linux-source-7.0.0")
MARK_RE = re.compile(r"^\s*(?://\s*linux:\s*(\S+)|/\*\s*linux:\s*(\S+)\s*\*/)\s*$")
FENCE_RE = re.compile(r"^\s*(```+|~~~+)")
SKIP = {"...", "/* ... */", "// ..."}


def norm(s):
    return re.sub(r"\s+", " ", s).strip()


def blocks(lines):
    """Yield (start_lineno, [lines]) for each fenced code block."""
    i = 0
    while i < len(lines):
        m = FENCE_RE.match(lines[i])
        if m:
            fence = m.group(1)
            j = i + 1
            while j < len(lines) and not lines[j].lstrip().startswith(fence[:3]):
                j += 1
            yield i + 2, lines[i + 1:j]
            i = j
        i += 1


def check_file(path, cache):
    errors = []
    with open(path, encoding="utf-8") as f:
        lines = f.read().split("\n")
    for lineno, body in blocks(lines):
        if not body:
            continue
        m = MARK_RE.match(body[0])
        if not m:
            continue
        rel = m.group(1) or m.group(2)
        full = os.path.join(KSRC, rel)
        if not os.path.isfile(full):
            errors.append(f"{path}:{lineno}: kernel file not found: {rel}")
            continue
        if rel not in cache:
            with open(full, encoding="utf-8", errors="replace") as f:
                cache[rel] = norm(f.read())
        text = cache[rel]
        for k, line in enumerate(body[1:], start=1):
            n = norm(line)
            if not n or n in SKIP:
                continue
            if n not in text:
                errors.append(f"{path}:{lineno + k}: not found in {rel}: {line.strip()}")
    return errors


def main():
    if len(sys.argv) < 2:
        sys.exit("usage: verify_kernel_quotes.py FILE...")
    if not os.path.isdir(KSRC):
        sys.exit(f"kernel sources missing: run scripts/setup.sh ({KSRC})")
    cache, errors = {}, []
    for p in sys.argv[1:]:
        errors += check_file(p, cache)
    for e in errors:
        print(e)
    sys.exit(1 if errors else 0)


if __name__ == "__main__":
    main()
