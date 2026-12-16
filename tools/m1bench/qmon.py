#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""qmon.py SOCK CMD [CMD...]: send human-monitor commands to a QEMU monitor socket (unix, server,nowait) and print each reply.
Standard library only. Used by run-spi-kbd.sh (pmemsave of the guest FDT, xp reads of the AIC)."""
import socket
import sys
import time


def main(argv):
    sock, cmds = argv[0], argv[1:]
    s = socket.socket(socket.AF_UNIX)
    for _ in range(50):
        try:
            s.connect(sock)
            break
        except OSError:
            time.sleep(0.1)
    s.settimeout(1.5)

    def rd():
        d = b""
        try:
            while True:
                c = s.recv(4096)
                if not c:
                    break
                d += c
        except OSError:
            pass
        return d

    rd()
    for c in cmds:
        s.sendall((c + "\n").encode())
        time.sleep(0.4)
        print(rd().decode(errors="replace").replace("\r", ""))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
