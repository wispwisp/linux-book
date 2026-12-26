#!/usr/bin/env python3
"""Build an Alpine package in the classic v2 format by hand.

A v2 .apk is a concatenation of gzip streams:
  [signature.tar.gz]  .SIGN.RSA256.<key>.pub: signature of control.tar.gz
  control.tar.gz      .PKGINFO (and install scripts), WITHOUT tar end blocks
  data.tar.gz         the files, each with a PAX header carrying its SHA1
Usage: mkapk2.py NAME VERSION ROOTDIR OUT.apk [PRIVATE_KEY.pem KEYNAME]
"""
import gzip
import hashlib
import io
import os
import subprocess
import sys
import tarfile

MTIME = 1798192800  # fixed timestamps make the package reproducible


def gz(data):
    return gzip.compress(data, compresslevel=9, mtime=0)


def tar_bytes(members, end=True):
    """members: list of (TarInfo, bytes or None) -> raw tar bytes."""
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode="w", format=tarfile.PAX_FORMAT) as t:
        for info, data in members:
            t.addfile(info, io.BytesIO(data) if data is not None else None)
    raw = buf.getvalue()
    if not end:
        # cut the two zero blocks (and padding) that end a tar archive,
        # so that the next gzip stream continues the same "tar"
        size = buf.tell()
        raw = raw[:size]
        while raw.endswith(b"\0" * 512):
            raw = raw[:-512]
    return raw


def info(name, size=0, mode=0o644, kind=tarfile.REGTYPE):
    i = tarfile.TarInfo(name)
    i.size, i.mode, i.type, i.mtime = size, mode, kind, MTIME
    i.uid = i.gid = 0
    i.uname = i.gname = "root"
    return i


def data_members(root):
    out = []
    for d, dirs, files in sorted(os.walk(root)):
        dirs.sort()
        rel = os.path.relpath(d, root)
        if rel != ".":
            out.append((info(rel, mode=0o755, kind=tarfile.DIRTYPE), None))
        for f in sorted(files):
            p = os.path.join(d, f)
            body = open(p, "rb").read()
            i = info(os.path.normpath(os.path.join(rel, f)), len(body),
                     os.stat(p).st_mode & 0o7777)
            # apk refuses v2 data without an embedded per-file checksum
            i.pax_headers = {"APK-TOOLS.checksum.SHA1": hashlib.sha1(body).hexdigest()}
            out.append((i, body))
    return out


def main():
    name, ver, root, out = sys.argv[1:5]
    data = gz(tar_bytes(data_members(root)))
    size = sum(os.path.getsize(os.path.join(d, f))
               for d, _, fs in os.walk(root) for f in fs)
    pkginfo = (f"pkgname = {name}\npkgver = {ver}\n"
               f"pkgdesc = greeting program, apk v2 format\n"
               f"url = https://example.org/greet\nbuilddate = {MTIME}\n"
               f"size = {size}\narch = x86_64\nlicense = MIT\norigin = {name}\n"
               f"depend = so:libc.so.6\n"
               f"datahash = {hashlib.sha256(data).hexdigest()}\n").encode()
    control = gz(tar_bytes([(info(".PKGINFO", len(pkginfo)), pkginfo)], end=False))
    sig = b""
    if len(sys.argv) > 6:
        key, keyname = sys.argv[5:7]
        s = subprocess.run(["openssl", "dgst", "-sha256", "-sign", key],
                           input=control, capture_output=True, check=True).stdout
        n = f".SIGN.RSA256.{keyname}.pub"
        sig = gz(tar_bytes([(info(n, len(s)), s)], end=False))
    with open(out, "wb") as f:
        f.write(sig + control + data)


main()
