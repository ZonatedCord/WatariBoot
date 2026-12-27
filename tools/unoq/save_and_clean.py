#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Save the board's ~/WatariBoot-host to a USB stick, then (separate command) delete it from the board (docs/procedures/m3a-host-unoq.md).

  save_and_clean.py list                  sizes only, changes nothing
  save_and_clean.py save   <stick folder> writes watari-board-<date>.tar and its .sha256 on the stick, reads it back, compares every file
  save_and_clean.py delete <that .tar>    compares the archive with the folder again, shows what goes, asks for the word CANCELLA, deletes

The venv is not saved: setup-host.sh --install makes it again. `delete` refuses if a file is missing from the archive, changed since the
save, or if the archive is on the same disk as the folder. It touches only ~/WatariBoot-host: not the desktop, Claude Code or packages.
The archive may hold prepared-fdt.dtb (the M1's serial number): keep the stick private. Exit: 0 done, 1 refused or failed, 2 usage.
"""
import hashlib
import os
import shutil
import sys
import tarfile
import time

SKIP = "venv"
CHUNK = 1 << 20


def digest(f):
    h = hashlib.sha256()
    for block in iter(lambda: f.read(CHUNK), b""):
        h.update(block)
    return h.hexdigest()


def inventory(root):
    """{relative path: ("f", size, sha256) | ("l", target) | ("d",)} of everything but the top-level venv."""
    out = {}

    def fail(e):
        raise e

    for base, dirs, files in os.walk(root, onerror=fail):
        if base == root and SKIP in dirs:
            dirs.remove(SKIP)
        for name in dirs + files:
            path = os.path.join(base, name)
            rel = os.path.relpath(path, root)
            if os.path.islink(path):
                out[rel] = ("l", os.readlink(path))
            elif os.path.isdir(path):
                out[rel] = ("d",)
            elif os.path.isfile(path):
                with open(path, "rb") as f:
                    out[rel] = ("f", os.path.getsize(path), digest(f))
            else:
                raise OSError("not a file, folder or link: %s" % rel)
    return out


def archived(tar_path):
    out = {}
    with tarfile.open(tar_path, "r:") as t:
        for m in t:
            if m.issym():
                out[m.name] = ("l", m.linkname)
            elif m.isdir():
                out[m.name] = ("d",)
            elif m.isreg():
                out[m.name] = ("f", m.size, digest(t.extractfile(m)))
            else:
                raise OSError("unexpected entry %s" % m.name)
    return out


def differences(folder, archive):
    return sorted(k for k in set(folder) | set(archive) if folder.get(k) != archive.get(k))


def drop_cache(f):
    """So that the check reads the stick, not the memory. Linux only; elsewhere it does nothing."""
    os.fsync(f.fileno())
    if hasattr(os, "posix_fadvise"):
        os.posix_fadvise(f.fileno(), 0, 0, os.POSIX_FADV_DONTNEED)


def same_disk(a, b):
    return os.stat(a).st_dev == os.stat(b).st_dev


def save(root, dest, same=same_disk):
    if not os.path.isdir(dest) or same(root, dest):
        print("REFUSED: %s is not a folder on another disk (is the stick mounted?)" % dest)
        return 1
    inv = inventory(root)
    need = sum(v[1] for v in inv.values() if v[0] == "f") + 2048 * len(inv) + (1 << 20)
    free = shutil.disk_usage(dest).free
    print("to save: %d entries, %d MB; free on the stick: %d MB" % (len(inv), need >> 20, free >> 20))
    if need > free:
        print("REFUSED: not enough room on the stick")
        return 1
    if need >= (4 << 30):
        print("REFUSED: 4 GB or more does not fit in one file on a FAT32 stick")
        return 1
    path = os.path.join(dest, time.strftime("watari-board-%Y%m%d-%H%M%S.tar"))
    with open(path, "xb") as raw:
        with tarfile.open(fileobj=raw, mode="w", format=tarfile.PAX_FORMAT) as t:
            t.dereference = False
            for rel in sorted(inv):
                info = t.gettarinfo(os.path.join(root, rel), arcname=rel)
                if info.islnk():                                  # a hard link: store the bytes, so every file stands alone
                    info.type, info.linkname, info.size = tarfile.REGTYPE, "", inv[rel][1]
                if info.isreg():
                    with open(os.path.join(root, rel), "rb") as f:
                        t.addfile(info, f)
                else:
                    t.addfile(info)
        raw.flush()
        drop_cache(raw)
    bad = differences(inv, archived(path))
    if bad:
        print("FAILED: the copy differs, do not delete anything: %s" % ", ".join(bad[:10]))
        return 1
    with open(path, "rb") as f:
        sha = digest(f)
    with open(path + ".sha256", "w") as f:
        f.write("%s  %s\n" % (sha, os.path.basename(path)))
        f.flush()
        os.fsync(f.fileno())
    print("SAVED AND CHECKED: %s\nsha256 %s" % (path, sha))
    return 0


def delete(root, tar_path, ask=input, same=same_disk):
    if os.path.islink(root) or not os.path.isdir(root):
        print("REFUSED: %s is not a real folder" % root)
        return 1
    if not os.path.isfile(tar_path) or same(root, tar_path):
        print("REFUSED: the archive must be on the stick, not on the board")
        return 1
    with open(tar_path + ".sha256") as f:
        want = f.read().split()[0]
    with open(tar_path, "rb") as f:
        if digest(f) != want:
            print("REFUSED: the archive no longer matches its sha256")
            return 1
    bad = differences(inventory(root), archived(tar_path))
    if bad:
        print("REFUSED: not in the archive, or changed since the save. Save again: %s" % ", ".join(bad[:10]))
        return 1
    print("This deletes %s from the board, venv included. It cannot be undone:" % root)
    for name in sorted(os.listdir(root)):
        print("  " + name)
    if ask("Type CANCELLA to delete: ").strip() != "CANCELLA":
        print("nothing deleted")
        return 1
    shutil.rmtree(root)
    print("DELETED. The copy is %s" % tar_path)
    return 0


def main(argv):
    root = os.path.join(os.path.expanduser("~"), "WatariBoot-host")
    if argv[:1] == ["list"] and len(argv) == 1:
        sizes = {}
        for rel, v in inventory(root).items():
            sizes[rel.split(os.sep)[0]] = sizes.get(rel.split(os.sep)[0], 0) + (v[1] if v[0] == "f" else 0)
        for k in sorted(sizes):
            print("%8.1f MB  %s" % (sizes[k] / 1e6, k))
        return 0
    try:
        if argv[:1] == ["save"] and len(argv) == 2:
            return save(root, argv[1])
        if argv[:1] == ["delete"] and len(argv) == 2:
            return delete(root, argv[1])
    except (OSError, tarfile.TarError) as e:
        print("FAILED, nothing deleted by this check: %s" % e)
        return 1
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
