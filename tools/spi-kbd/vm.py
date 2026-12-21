#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Drive the build VM through the QEMU HMP monitor.

vm.py SOCK mon <command...>     raw monitor command
vm.py SOCK shot FILE.png        wake the display, then screendump
vm.py SOCK key <k> [<k>...]     sendkey each (e.g. meta_l-r, ret, alt-s)
vm.py SOCK type <text>          type text on an Italian keyboard layout
"""
import socket
import sys
import time

# Italian layout: character -> QEMU key name (physical US position)
IT = {
    " ": "spc", "\n": "ret", "\\": "grave_accent", "|": "shift-grave_accent",
    ".": "dot", ":": "shift-dot", ",": "comma", ";": "shift-comma",
    "-": "slash", "_": "shift-slash", "/": "shift-7", "(": "shift-8",
    ")": "shift-9", "=": "shift-0", "!": "shift-1", '"': "shift-2",
    "$": "shift-4", "%": "shift-5", "&": "shift-6", "'": "minus",
    "?": "shift-minus", "+": "bracket_right", "*": "shift-bracket_right",
    "<": "less", ">": "shift-less", "@": "alt_r-semicolon", "#": "alt_r-apostrophe",
}


def keyname(ch):
    if ch in IT:
        return IT[ch]
    if ch.isascii() and ch.isalpha():
        return "shift-" + ch.lower() if ch.isupper() else ch
    if ch.isascii() and ch.isdigit():
        return ch
    raise SystemExit(f"no key mapping for {ch!r}")


class Monitor:
    def __init__(self, path):
        self.s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.s.connect(path)
        self.s.settimeout(20)
        self._until_prompt()

    def _until_prompt(self):
        buf = b""
        while b"(qemu) " not in buf:
            d = self.s.recv(4096)
            if not d:
                break
            buf += d
        return buf.decode(errors="replace")

    def cmd(self, line):
        self.s.sendall(line.encode() + b"\n")
        try:
            return self._until_prompt()
        except (TimeoutError, ConnectionError):
            return ""


def main():
    sock, op, args = sys.argv[1], sys.argv[2], sys.argv[3:]
    m = Monitor(sock)
    if op == "mon":
        print(m.cmd(" ".join(args)).split("\r\n", 1)[-1])
    elif op == "shot":
        m.cmd("sendkey shift")
        time.sleep(1.5)
        m.cmd(f'screendump "{args[0]}" -f png')
    elif op == "key":
        for k in args:
            m.cmd(f"sendkey {k}")
            time.sleep(0.4)
    elif op == "type":
        for ch in " ".join(args):
            m.cmd(f"sendkey {keyname(ch)}")
            time.sleep(0.08)
    else:
        raise SystemExit(__doc__)


if __name__ == "__main__":
    main()
