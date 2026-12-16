#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Writes disc-ok.trace and disc-ok.actions: a synthetic discovery run (own encoder and CRC).

Built from the wire facts of Asahi spi-hid-apple-core.c (facts only, no code taken):
  boot = a full 256-byte packet, length 4, data A0 80 00 00 [verified: spihid_process_read];
  requests go to packet device 0xD0 with flag 0x40 and message type bytes (0x20,0x01,0xD0),
  (0x20,0x02,<iface>), (0x20,0x10,<iface>) [verified: spihid_apple_core_probe];
  replies to our writes carry flag 0x40, input reports 0x20 [verified: spihid_process_message].
The packet device of a reply is not checked by the source: 0xD0 here is [hypothesis].
Not captured from any device. Run: python3 -I gen-disc-ok.py   (from this directory)
"""
KB = bytes.fromhex("05010906a101050719e029e71500250175019508810295017508810195057501050819012905910295017503910195067508150025650507190029658100c0")
TP = bytes.fromhex("05010902a1010901a100050919012903150025019503750181029501750581010501093009311581257f750895028106150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500150015001500c0c0")

def crc16(b):                       # CRC-16/ARC, bitwise, reflected
    r = 0
    for x in b:
        r ^= x
        for _ in range(8):
            r = (r >> 1) ^ 0xA001 if r & 1 else r >> 1
    return r

def pkt(flags, dev, offset, remain, data):
    p = bytearray(256)
    p[0], p[1] = flags, dev
    p[2:4] = offset.to_bytes(2, "little")
    p[4:6] = remain.to_bytes(2, "little")
    p[6:8] = len(data).to_bytes(2, "little")
    p[8:8 + len(data)] = data
    p[254:256] = crc16(p[:254]).to_bytes(2, "little")
    return bytes(p)

def msg(t0, t1, t2, mid, rsplen, payload):
    m = bytes([t0, t1, t2, mid]) + rsplen.to_bytes(2, "little") + len(payload).to_bytes(2, "little") + payload
    return m + crc16(m).to_bytes(2, "little")

trace, acts = [], []
def tx(p): trace.append("tx " + p.hex())
def rx(p): trace.append("rx " + p.hex())

def step(name, it, replies, request):
    acts.append(f"SEND_PACKET {name} {it}")
    tx(request)
    for i, rep in enumerate(replies):
        acts.append(f"WAIT_READY {name} {it} 1000000")
        acts.append(f"READ_PACKET {name} {it}")
        rx(rep)

def reply(t1, t2, mid, rsplen, payload):          # flag 0x40: the answer to a write
    return pkt(0x40, 0xD0, 0, 0, msg(0x20, t1, t2, mid, rsplen, payload))

status = pkt(0x20, 0x00, 0, 0, msg(0x10, 0xE0, 0x00, 7, 0, bytes([0xE0, 0, 0, 0, 0])))
kbd_in = pkt(0x20, 0x01, 0, 0, msg(0x10, 0x01, 0x00, 9, 0, bytes(range(1, 9))))

acts += ["WAIT_READY boot 0 1000000", "READ_PACKET boot 0"]
rx(pkt(0x20, 0x00, 0, 0, bytes([0xA0, 0x80, 0, 0])))

info = bytes([0x01, 0, 0x02, 0]) + (3).to_bytes(2, "little") + bytes(range(0x10, 0x10 + 18))   # 24 bytes
assert len(info) == 24
step("device-info", 0, [status, reply(0x01, 0xD0, 0, 0, info)],
     pkt(0x40, 0xD0, 0, 0, msg(0x20, 0x01, 0xD0, 0, 0, b"")))
for i in range(3):
    ifo = bytes([0, i, 0, 0, 0, 0]) + bytes(10)
    reps = ([kbd_in] if i == 1 else []) + [reply(0x02, i, 1 + i, 0x200, ifo)]
    step("iface-info", i, reps, pkt(0x40, 0xD0, 0, 0, msg(0x20, 0x02, i, 1 + i, 0x200, b"")))
m = msg(0x20, 0x10, 1, 4, 0x200, KB)
step("report-desc", 1, [pkt(0x40, 0xD0, 0, 0, m)], pkt(0x40, 0xD0, 0, 0, msg(0x20, 0x10, 1, 4, 0x200, b"")))
m = msg(0x20, 0x10, 2, 5, 0x200, TP)
req = pkt(0x40, 0xD0, 0, 0, msg(0x20, 0x10, 2, 5, 0x200, b""))
acts.append("SEND_PACKET report-desc 2"); tx(req)
for part in (pkt(0x40, 0xD0, 0, len(m) - 246, m[:246]), pkt(0x40, 0xD0, 246, 0, m[246:])):
    acts += ["WAIT_READY report-desc 2 1000000", "READ_PACKET report-desc 2"]
    rx(part)
acts.append("DONE 3 0 %d %d 1" % (len(KB), len(TP)))

HDR = ("# SPDX-License-Identifier: MIT\n"
       "# Source: synthetic, written by gen-disc-ok.py (own encoder and CRC) from the wire facts of Asahi\n"
       "# spi-hid-apple-core.c (facts only); the reply packet device 0xD0 is [hypothesis]. Not captured from a device.\n")
open("disc-ok.trace", "w").write(HDR + "\n".join(trace) + "\n")
open("disc-ok.actions", "w").write(HDR + "\n".join(acts) + "\n")
