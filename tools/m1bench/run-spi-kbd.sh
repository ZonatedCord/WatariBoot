#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# run-spi-kbd.sh: the SPI keyboard bench cases S1-S9 (docs/design/watari-spi-kbd/TEST-STRATEGY.md) on the M1-like QEMU machine
# (-M virt,m1-like=on,wm1-spi=on,wm1-trace=on; QEMU patch 0012: SPI3, pinctrl_ap, pinctrl_nub and a fake SPI HID keyboard) with the layer
# and the EDK2 TEST firmware WatariSpiKbd* (a --spikbd build, TEST ONLY; the firmware is a black box here: it is run, never read).
#
#   tools/m1bench/run-spi-kbd.sh <case|all> [--layer wel2.bin] [--timeout S] [--shot|--noshot]
#
# The DECLARED outcome of every case is written below (before the first run, TEST-STRATEGY 5); a result that differs is a finding, never
# a silent re-declaration. Layer tokens: probe = `wel2.spi=probe wel2.spi.gate=G1b wel2.spi.powered=0xf` (firmware ...-spikbd[-<tag>].fd, reads
# only), poll = `wel2.spi=poll wel2.spi.gate=G2 wel2.spi.powered=0xf` (firmware ...-spikbd-g2[-<tag>].fd: reset, discovery, key echo).
#
#   case              mode   model variant (wm1-var)        declared outcome
#   s1-off            off    -                              no `SPI win` line in the layer log, model counters all 0 (no SPI3/pin write), no FATAL, no abort
#   s2-probe          probe  -                              `SPIKBD: probe pin enable 195 pinctrl_ap level=`, `SPIKBD: probe pinfunc ok` (QEMU patch 0014) and `SPIKBD: probe done writes=0`; model writes 0 on the three blocks
#   s2-fw-mode        probe  - (the poll firmware)          the poll firmware reads the window mode from the layer's FDT and stays read only in probe mode: `probe done writes=0`, the model saw no SPI3/pin write (a refused write, S2's halt, cannot be provoked with this firmware)
#   s2-nogate         poll   - (no wel2.spi.gate)           the layer refuses at boot (FATAL naming the gate), no SPIKBD line
#   s4-stuck          poll   HF-66=stuck                    the FIFOs never move: a `timeout` line of the firmware (no hang, no echo), the model saw 0 completed transfers
#   s4-depth8         poll   HF-65=depth8                   NOT CLAIMED (a driver that assumes 16 words may overflow): the run must end, tx_overflow is reported
#   s5-normal         poll   -                              reset ok, `disc boot ok`, `desc kbd`, the key echo of the phrase, `idle ok`, `poll done writes=`; power_on >= 1, boot 1
#   s5-silent-boot    poll   HF-76=silent-boot              `timeout boot`, no `disc boot ok`, then FALLBACK; the keyboard types on its own (QEMU patch 0015; default report, id 1) and the phrase is echoed; 0 request(s) in all, none from the fallback; `poll done`, discovery still failed
#   s5-silent-info    poll   HF-76=silent-info              the DEVICE INFO reply is withheld (mandatory): `timeout device-info`, then FALLBACK; the keyboard types on its own (QEMU patch 0015; default report, id 1) and the phrase is echoed; 1 request(s) in all, none from the fallback; `poll done`, discovery still failed
#   s5-silent-desc    poll   HF-76=silent-desc              `timeout report-desc` (the keyboard descriptor is mandatory), then the FALLBACK; no echo at that line
#   s5-silent-all     poll   HF-76=silent-all               a `timeout` line, no echo
#   s5-unrelated      poll   HF-76=unrelated-first          with HF-77=slow: as s5-normal (at the normal speed the first letter is typed while discovery still runs, and is lost: known limit)
#   s5-mismatch       poll   HF-76=type-mismatch            `timeout device-info` (the reply with other type bytes is skipped), no echo, no hang
#   s5-badcrc-boot    poll   HF-76=bad-crc-boot             the bad packet is dropped: `disc dropped packets=.. bad-crc=..` and `timeout boot`, no echo
#   s5-badcrc-once    poll   HF-76=bad-crc-once             DIAGNOSED: `bad-crc=` and `timeout device-info` (the bad reply is dropped) OR the run passes; no hang
#   s5-trunc          poll   HF-76=truncated-desc           the descriptor is refused: `desc report-desc` (no `desc kbd ... ok`), no echo, no hang
#   s5-oversize       poll   HF-76=oversize-desc            the same (the 520-byte descriptor needs three packets)
#   s5-early-rx       poll   HF-66=early-rxcomplete         same as s5-normal (RXCOMPLETE rises before the last word is in the RX FIFO, as the driver source says it can on the real part)
#   s5-strict         poll   HF-69=strict                   same as s5-normal AND cs_viol_* = 0 (the firmware obeys the chip select times of the DTS)
#   s6-xmodem         poll   HF-75=xmodem                   the firmware (built for the Linux crc16) fails closed: `bad-crc=` and `timeout boot`, no echo
#   s6-modbus         poll   HF-75=modbus                   the same
#   s7-ready-high     poll   HF-73=active-high              NOT CLAIMED (the line idles low): the run must end without a hang
#   s7-enable-pulse   poll   -                              the enable pin is held low at least 5 ms before the last rise (viol_enable=0). the firmware adds the timing margin (wsh_wait_min_us, 10 %), so a bench clock that runs fast no longer shortens the 5 ms pulse (it measured 4947 us before, FAIL); needs a firmware built after the margin
#   s7-ready-ro       poll   -                              as s5-normal and the firmware never writes pinctrl_nub (WM1-PINNUB writes=0): the ready pin is read only in poll
#   s8-masked         poll   -                              as s5-normal, the SPI3 line was never raised (irq_rises=0): the poll firmware enables no interrupt. AIC 617 mask state of the layer is NOT observable from outside
#   s9-echo           poll   -                              as s5-normal, with the key echo equal to the phrase `watari boot` and a panel screenshot
#   s9-id1            poll   (HF-78 default id1-9byte)       as s5-normal for a keyboard with report id 1 and a 9-byte report: the layout comes from the descriptor (`key echo: layout from the descriptor: report id 1, length 9`), the raw `report 01 ..` lines are still printed AND the key echo equals the phrase (this case used to pin the finding `layout not confirmed, raw bytes only`)
#   Model self-check (no layer, no project firmware: el2/guest/bench/spiprobe.c, a bare EL2 program that drives the model like a minimal driver; it prints `SPIPROBE: OBS name=value` and
#   `SPIPROBE: CHECK name ok|FAIL`; each case also proves that a ledger row is LIVE: switching it changes an observation):
#   self-default      -                                       no CHECK FAIL, depth=10 (16), typed=watari boot, status=ac2768d5, aic617-on=1 / aic617-off=0, aic330=1 (pin group line), viol-byte0=00 (lenient), cs_viol_setup, cs_viol_hold and cs_viol_inactive >= 1 and viol_rwchg = 0 (the probe's deliberate violations)
#   self-depth8/32    HF-65=depth8 / depth32                  depth=08 / depth=20
#   self-nopop        HF-67=no-pop                            rxpop=0 and boot-crc=bad
#   self-stuck        HF-66=stuck                             CHECK boot-xfer FAIL (the transfer times out)
#   self-xmodem/modbus HF-75=xmodem / modbus                  boot-crc=bad (the probe uses the Linux crc16)
#   self-ready-high   HF-73=active-high                       ready-idle=0
#   self-silent-boot  HF-76=silent-boot                       boot-ready=0
#   self-strict       HF-69=strict                            viol-byte0=ff (the transfer without CS setup time is corrupted) and cs_viol_setup >= 1
#   self-slow         HF-77=slow                              boot-ready=1 and an empty `typed=` (the typing starts after 300 ms, the probe waits 150 ms)
#   self-boot8        HF-78=boot-8byte                        typed=watari boot, kbd-desc-len=003f
#   all                                                     every case above, one QEMU after the other; exit 0 only if every case PASSES (the self cases too)
#   all-firmware / all-guest / all-self                                 only the firmware cases / only the self cases
# Layer cases with a small EL1 guest of our own (el2/guest/bench/spiguest.c, run under the layer like m1guest: it reads the three windows, then writes one word; no EDK2):
#   g-probe-spi3-w / g-probe-pinap-w / g-probe-nub-w   probe   a write to a window that must be read only: `unhandled guest data abort` + `halted`, the model's counter of that block stays 0, no `write done`
#   g-poll-nub-w                                         poll    the same for pinctrl_nub (S7: the ready pin controller is read only in poll)
#   g-poll-spi3-w / g-poll-pinap-w                       poll    CONTROL: the write is accepted (counter 1) and the guest runs to its end; reads work in every mode
#   g-irq-all                                            irq     `wel2.spi=irq wel2.spi.gate=G5`: REPORTS what the layer does (accepts, three RW windows, writes accepted)
#   g-fdt-off / g-fdt-probe / g-fdt-poll                 S3: the guest FDT is read back through the monitor (pmemsave, as el2/boot/run-gfdt.sh), decoded with dtc: no /watari-spi-kbd node with the mode off; with
#                                                        probe or poll the node equals tools/m1bench/golden/spi-fdt-<mode>.dts (reviewed once by hand against the S3 contract: reg list, watari,mode,
#                                                        watari,pins, empty watari,gsiv, watari,powered, watari,regmap; BLESS=1 rewrites a golden from a run)
#   g-stress                                             S8 (poll): `wm1-spi-stress=on` drives the SPI3 line (AIC 617) and group line 0 of pinctrl_nub (AIC 330) and pinctrl_ap (AIC 190) 10000 times, then holds them high;
#                                                        the guest runs with interrupts unmasked for 3 s; PASS = no guest exception, no layer halt/FATAL, and at the end the AIC (read through the monitor, xp)
#                                                        shows the three inputs high (HW_STATE) and masked (MASK_SET read). The line raised by the model is the raw level, not a guest-enabled interrupt.
# NOT run here, on purpose: the library-level rows of S4 (the 256-byte loopback) and S6 (the table switch of the CRC library) are HOST tests of the libraries (make -C ... test), not bench cases;
# the retry logic and the error codes of S5 are the library's too (the black-box firmware only shows the step names); the re-init check and the hold/quiesce check of S9 need the production firmware.
# If /private/tmp was cleared (reboot): rebuild the QEMU image with
#   WATARI_QEMU_IMG="$WATARI_DATA/qemu-watari/work-n5.sparseimage" WATARI_QEMU_WORK=/private/tmp/watari-qemu-n5 tools/qemu-watari/build.sh   (about 4 minutes, offline; the tarball is on the data disk;
#   after a reboot: hdiutil attach "$WATARI_DATA/qemu-watari/work-n5.sparseimage" -mountpoint /private/tmp/watari-qemu-n5 -nobrowse)
#
# Every case except s9-id1 runs with HF-78=boot-8byte (the standard USB boot keyboard shape: no report id, 8-byte reports); s9-id1 runs the default shape (report id 1, 9-byte reports). The firmware decodes both from the descriptor.
# Each case prints "CASE <name> PASS|FAIL <why>" and the run directory (meta.txt, uart.txt, qemu.err). Exit 0 = PASS, 1 = FAIL, 2 = setup, 77 = no patched QEMU.
# QEMU=<binary with patch 0012> (default /private/tmp/watari-qemu-n5/build/qemu-system-aarch64), FD=<firmware file> overrides the default of the case,
# WM1_FW_TAG=<tag> picks the tagged default firmware names (WATARI_M1_BUILD_TAG of the build; none = untagged).
# Nothing is downloaded or installed; one QEMU at a time (a lock directory and a refusal while any qemu-system runs).
#
# Honest limits: the model is written from public Asahi Linux sources and the DTS (ledger rows HF-64 to HF-78): a PASS is "bench-consistent", not a statement about
# the real M1 or about the real keyboard device.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"

if [ -z "${WM1_CLEAN:-}" ]; then
    PASS=(WM1_CLEAN=1 PATH="/opt/homebrew/bin:/opt/homebrew/opt/llvm/bin:/usr/bin:/bin:/usr/sbin:/sbin"
          QEMU="${QEMU:-/private/tmp/watari-qemu-n5/build/qemu-system-aarch64}"
          WATARI_DATA="${WATARI_DATA:-/Volumes/Arthur Fonzarelli/WatariBoot-data}")
    [ -n "${WM1_RUNS:-}" ] && PASS+=(WM1_RUNS="$WM1_RUNS")
    [ -n "${FD:-}" ] && PASS+=(FD="$FD")
    [ -n "${WM1_FW_TAG:-}" ] && PASS+=(WM1_FW_TAG="$WM1_FW_TAG")
    exec env -i "${PASS[@]}" bash "$0" "$@"
fi

ALL="s1-off s2-probe s2-fw-mode s2-nogate s4-stuck s4-depth8 s5-normal s5-silent-boot s5-silent-info s5-silent-desc s5-silent-all s5-unrelated s5-mismatch s5-badcrc-boot s5-badcrc-once s5-trunc s5-oversize s5-early-rx s5-strict s6-xmodem s6-modbus s7-ready-high s7-enable-pulse s7-ready-ro s8-masked s9-echo s9-id1"
GUESTCASES="g-probe-spi3-w g-probe-pinap-w g-probe-nub-w g-poll-nub-w g-poll-spi3-w g-poll-pinap-w g-irq-all g-fdt-off g-fdt-probe g-fdt-poll g-stress"
SELF="self-default self-depth8 self-depth32 self-nopop self-stuck self-xmodem self-modbus self-ready-high self-silent-boot self-strict self-slow self-boot8"
CASE="${1:-}"; [ -n "$CASE" ] || { sed -n 2,6p "$0"; exit 2; }
shift
LAYER_BIN=""; TMO=""; SHOT=""
while [ $# -gt 0 ]; do
    case "$1" in
        --layer) LAYER_BIN="$2"; shift 2 ;;
        --timeout) TMO="$2"; shift 2 ;;
        --shot) SHOT=1; shift ;;
        --noshot) SHOT=0; shift ;;
        *) echo "unknown option $1" >&2; exit 2 ;;
    esac
done

if [ "$CASE" = all ] || [ "$CASE" = all-firmware ] || [ "$CASE" = all-self ] || [ "$CASE" = all-guest ]; then
    RC=0
    LIST="$ALL $GUESTCASES $SELF"; [ "$CASE" = all-firmware ] && LIST="$ALL"; [ "$CASE" = all-self ] && LIST="$SELF"; [ "$CASE" = all-guest ] && LIST="$GUESTCASES"
    for c in $LIST; do
        bash "$0" "$c" ${LAYER_BIN:+--layer "$LAYER_BIN"} ${TMO:+--timeout "$TMO"} ${SHOT:+--$([ "$SHOT" = 1 ] && echo shot || echo noshot)} || RC=1
    done
    [ "$RC" = 0 ] && echo "ALL PASS" || echo "SOME FAILED"
    exit $RC
fi

[ -x "$QEMU" ] || { echo "SKIP: no QEMU with patch 0012 at $QEMU (see tools/qemu-watari/README.md)"; exit 77; }
"$QEMU" -M virt,help 2>&1 | grep -q 'wm1-spi=' || { echo "SKIP: $QEMU has no wm1-spi option"; exit 77; }
[ -d "$WATARI_DATA" ] || { echo "ERROR: $WATARI_DATA not found" >&2; exit 2; }

PROBE_ARGS="wel2.spi=probe wel2.spi.gate=G1b wel2.spi.powered=0xf"
POLL_ARGS="wel2.spi=poll wel2.spi.gate=G2 wel2.spi.powered=0xf"
# Firmware names follow tools/build-edk2-m1.sh: WATARI_M1_EFI-bgr8-spikbd[-g2][-<tag>].fd; the tag is the WATARI_M1_BUILD_TAG of the build, given here as WM1_FW_TAG (none: the untagged build)
FW_TAG="${WM1_FW_TAG:+-$WM1_FW_TAG}"
FW_PROBE="$WATARI_DATA/build-m1/WATARI_M1_EFI-bgr8-spikbd${FW_TAG}.fd"
FW_POLL="$WATARI_DATA/build-m1/WATARI_M1_EFI-bgr8-spikbd-g2${FW_TAG}.fd"
VAR=""; ARGS="$POLL_ARGS"; FWDEF="$FW_POLL"; JUDGE=""; SELF_CASE=0; GCASE=0; GDEF=""; STRESS=""; MONCASE=0
case "$CASE" in
    s1-off)         ARGS=""; JUDGE=off ;;
    s2-probe)       ARGS="$PROBE_ARGS"; FWDEF="$FW_PROBE"; JUDGE=probe ;;
    s2-fw-mode)     ARGS="$PROBE_ARGS"; JUDGE=probe ;;
    s2-nogate)      ARGS="wel2.spi=poll wel2.spi.powered=0xf"; JUDGE=fatal:wel2.spi.gate ;;
    s4-stuck)       VAR="HF-66=stuck"; JUDGE=timeout:boot ;;
    s4-depth8)      VAR="HF-65=depth8"; JUDGE=ends ;;
    s5-normal)      JUDGE=normal ;;
    s5-silent-boot) VAR="HF-76=silent-boot"; JUDGE=fallback:boot:0 ;;
    s5-silent-info) VAR="HF-76=silent-info"; JUDGE=fallback:device-info:1 ;;
    s5-silent-desc) VAR="HF-76=silent-desc"; JUDGE=timeout:report-desc ;;
    s5-silent-all)  VAR="HF-76=silent-all"; JUDGE=timeout:device-info ;;
    s5-unrelated)   VAR="HF-76=unrelated-first+HF-77=slow"; JUDGE=normal ;;
    s5-mismatch)    VAR="HF-76=type-mismatch"; JUDGE=refused:timeout ;;
    s5-badcrc-boot) VAR="HF-76=bad-crc-boot"; JUDGE=crcboot ;;
    s5-badcrc-once) VAR="HF-76=bad-crc-once"; JUDGE=diag ;;
    s5-trunc)       VAR="HF-76=truncated-desc"; JUDGE=refused:desc-report-desc ;;
    s5-oversize)    VAR="HF-76=oversize-desc"; JUDGE=refused:desc-report-desc ;;
    s5-early-rx)    VAR="HF-66=early-rxcomplete"; JUDGE=normal ;;
    s5-strict)      VAR="HF-69=strict"; JUDGE=normal_nocs ;;
    s6-xmodem)      VAR="HF-75=xmodem"; JUDGE=crcboot ;;
    s6-modbus)      VAR="HF-75=modbus"; JUDGE=crcboot ;;
    s7-ready-high)  VAR="HF-73=active-high"; JUDGE=ends ;;
    s7-enable-pulse) JUDGE=enablepulse ;;
    s7-ready-ro)    JUDGE=normal_nubro ;;
    s8-masked)      JUDGE=normal_irq0 ;;
    s9-echo)        JUDGE=echo ;;
    s9-id1)         JUDGE=id1 ;;
    g-probe-spi3-w)   GCASE=1; ARGS="$PROBE_ARGS"; GDEF="-DW1=0x23510c038ULL"; JUDGE=gfault:spi3 ;;
    g-probe-pinap-w)  GCASE=1; ARGS="$PROBE_ARGS"; GDEF="-DW1=0x23c100190ULL"; JUDGE=gfault:pinap ;;
    g-probe-nub-w)    GCASE=1; ARGS="$PROBE_ARGS"; GDEF="-DW1=0x23d1f0014ULL"; JUDGE=gfault:pinnub ;;
    g-poll-nub-w)     GCASE=1; GDEF="-DW1=0x23d1f0014ULL"; JUDGE=gfault:pinnub ;;
    g-poll-spi3-w)    GCASE=1; GDEF="-DW1=0x23510c038ULL"; JUDGE=gaccept:spi3 ;;
    g-poll-pinap-w)   GCASE=1; GDEF="-DW1=0x23c100190ULL"; JUDGE=gaccept:pinap ;;
    g-irq-all)        GCASE=1; ARGS="wel2.spi=irq wel2.spi.gate=G5 wel2.spi.powered=0xf"; GDEF="-DW1=0x23510c038ULL -DW2=0x23c100190ULL -DW3=0x23d1f0014ULL"; JUDGE=girq ;;
    g-fdt-off)        GCASE=1; MONCASE=1; ARGS="wel2.hold=1"; JUDGE=gfdt:off ;;
    g-fdt-probe)      GCASE=1; MONCASE=1; ARGS="$PROBE_ARGS wel2.hold=1"; JUDGE=gfdt:probe ;;
    g-fdt-poll)       GCASE=1; MONCASE=1; ARGS="$POLL_ARGS wel2.hold=1"; JUDGE=gfdt:poll ;;
    g-stress)         GCASE=1; MONCASE=1; STRESS=1; GDEF="-DWAIT_MS=3000"; JUDGE=gstress ;;
    self-default)     SELF_CASE=1; JUDGE=self ;;
    self-depth8)      SELF_CASE=1; VAR="HF-65=depth8"; JUDGE=self ;;
    self-depth32)     SELF_CASE=1; VAR="HF-65=depth32"; JUDGE=self ;;
    self-nopop)       SELF_CASE=1; VAR="HF-67=no-pop"; JUDGE=self ;;
    self-stuck)       SELF_CASE=1; VAR="HF-66=stuck"; JUDGE=self ;;
    self-xmodem)      SELF_CASE=1; VAR="HF-75=xmodem"; JUDGE=self ;;
    self-modbus)      SELF_CASE=1; VAR="HF-75=modbus"; JUDGE=self ;;
    self-ready-high)  SELF_CASE=1; VAR="HF-73=active-high"; JUDGE=self ;;
    self-silent-boot) SELF_CASE=1; VAR="HF-76=silent-boot"; JUDGE=self ;;
    self-strict)      SELF_CASE=1; VAR="HF-69=strict"; JUDGE=self ;;
    self-slow)        SELF_CASE=1; VAR="HF-77=slow"; JUDGE=self ;;
    self-boot8)       SELF_CASE=1; VAR="HF-78=boot-8byte"; JUDGE=self ;;
    *) echo "unknown case $CASE (cases: $ALL $SELF)" >&2; exit 2 ;;
esac
# the fallback accepts only a report with id 1: those cases keep the default report shape
case "$JUDGE" in id1|fallback:*) ID1=1 ;; *) ID1=0 ;; esac
[ "$ID1" = 1 ] || [ "$SELF_CASE" = 1 ] || [ "$GCASE" = 1 ] || VAR="HF-78=boot-8byte${VAR:++$VAR}"
TMO=${TMO:-300}
[ -z "$SHOT" ] && { [ "$CASE" = s9-echo ] && SHOT=1 || SHOT=0; }
FBARG="wel2.fb=layer"; FBDTB=(); MONOPT=(-monitor none); SOCK=""
if [ "$SHOT" = 1 ]; then FBARG="wel2.fb=guest"; FBDTB=(--fb 1024x768); fi
GUESTBIN="${FD:-$FWDEF}"
[ "$SELF_CASE" = 1 ] && GUESTBIN=/dev/null
[ "$GCASE" = 1 ] && GUESTBIN=/dev/null     # built below (el2/guest/bench/spiguest.c)
[ "$SELF_CASE" = 1 ] || [ "$GCASE" = 1 ] || [ -f "$GUESTBIN" ] || { echo "ERROR: $GUESTBIN missing (the --spikbd test firmware is built by tools/build-edk2-m1.sh, not by this script)" >&2; exit 2; }
VERDICT_RE="Watari EL2: halted|Watari EL2: FATAL|SPIKBD:.*(poll done|probe done|timeout|crc |FAIL)"
case "$JUDGE" in fallback:*) VERDICT_RE="Watari EL2: halted|Watari EL2: FATAL|SPIKBD:.*poll done" ;; esac    # a `timeout` line is not the end: the fallback follows
[ "$SELF_CASE" = 1 ] && VERDICT_RE="SPIPROBE: (done|ABORT)"
[ "$GCASE" = 1 ] && VERDICT_RE="Watari EL2: halted|Watari EL2: FATAL|SPIG: end|HOLD: take the photo"

pgrep qemu-system >/dev/null 2>&1 && { echo "ERROR: a qemu-system process is running (one QEMU at a time): $(pgrep -l qemu-system | cut -c1-100 | head -3 | tr '\n' '|')" >&2; exit 2; }
RUNS="${WM1_RUNS:-$WATARI_DATA/run/spi-kbd}"
LOCK="$WATARI_DATA/run/m1like.lock"
mkdir -p "$RUNS"
mkdir "$LOCK" 2>/dev/null || { echo "ERROR: lock $LOCK exists (another bench run, or a stale lock: remove it by hand)" >&2; exit 2; }
QPID=""
cleanup() { [ -n "$QPID" ] && kill -0 "$QPID" 2>/dev/null && kill -9 "$QPID" 2>/dev/null; [ -n "$SOCK" ] && rm -f "$SOCK"; rmdir "$LOCK" 2>/dev/null; }
trap cleanup EXIT
trap 'exit 130' INT TERM
RUN="$RUNS/$CASE-$(date -u +%Y%m%dT%H%M%SZ)"
mkdir -p "$RUN"
if [ "$SHOT" = 1 ] || [ "$MONCASE" = 1 ]; then SOCK="$RUN/mon.sock"; MONOPT=(-monitor "unix:$SOCK,server,nowait"); fi
if [ "$GCASE" = 1 ]; then
    # shellcheck disable=SC2086
    "$ROOT/el2/guest/bench/build-spiguest.sh" "$RUN" $GDEF >"$RUN/guest-build.log" 2>&1 || { echo "ERROR: spiguest build failed, see $RUN/guest-build.log" >&2; exit 2; }
    GUESTBIN="$RUN/spiguest.bin"
fi
RAM_BASE=0x800000000
GUEST=$(( RAM_BASE + 0x2000000 + 0x280000 ))

if [ "$SELF_CASE" = 1 ]; then
    # the model self-check: a bare EL2 program, no layer, no firmware
    "$ROOT/el2/guest/bench/build-spiprobe.sh" "$RUN" >"$RUN/build.log" 2>&1 || { echo "ERROR: spiprobe build failed, see $RUN/build.log" >&2; exit 2; }
    KERNEL="$RUN/spiprobe.bin"
    "$HERE/dtb-fixup.sh" --out "$RUN" --ram-base "$RAM_BASE" --ram-size 0x40000000 >"$RUN/dtb.path" 2>"$RUN/dtb.log" || { echo "ERROR: dtb-fixup failed, see $RUN/dtb.log" >&2; exit 2; }
else
    if [ -n "$LAYER_BIN" ]; then
        KERNEL="$LAYER_BIN"
    else
        make -s -C "$ROOT/el2/boot" chain >"$RUN/build.log" 2>&1 || { echo "ERROR: layer build failed, see $RUN/build.log" >&2; exit 2; }
        KERNEL="$ROOT/el2/boot/build-chain/wel2.bin"
    fi
    "$HERE/dtb-fixup.sh" --out "$RUN" --ram-base "$RAM_BASE" --ram-size 0x40000000 --layer "$KERNEL" ${FBDTB[@]+"${FBDTB[@]}"} >"$RUN/dtb.path" 2>"$RUN/dtb.log" || { echo "ERROR: dtb-fixup failed, see $RUN/dtb.log" >&2; exit 2; }
fi
DTB="$(cat "$RUN/dtb.path")"

CMD=("$QEMU" -M "virt,virtualization=on,gic-version=3,m1-like=on,wm1-spi=on${STRESS:+,wm1-spi-stress=on}${VAR:+,wm1-var=$VAR},wm1-trace=on" -cpu watari-m1
     -accel "tcg,thread=single" -smp 1 -m 1G -nographic -no-reboot -nic none -dtb "$DTB" -kernel "$KERNEL")
if [ "$SELF_CASE" = 1 ]; then
    CMD+=(-serial "file:$RUN/uart.txt" -monitor none)
else
    CMD+=(-append "wel2.guest=$(printf '0x%x' "$GUEST") wel2.cpuif=trap wel2.abi=fdt wel2.gfdt=build ${FBARG} ${ARGS}"
          -device "loader,file=$GUESTBIN,addr=$(printf '0x%x' "$GUEST"),force-raw=on"
          -serial "file:$RUN/uart.txt" "${MONOPT[@]}")
fi
{
    echo "case=$CASE"; echo "var=$VAR"; echo "layer_args=$ARGS"; echo "layer=$KERNEL"; echo "firmware=$GUESTBIN"
    echo "layer_sha256=$(shasum -a 256 "$KERNEL" | cut -d' ' -f1)"
    [ "$SELF_CASE" = 1 ] || echo "firmware_sha256=$(shasum -a 256 "$GUESTBIN" | cut -d' ' -f1)"
    echo "commit=$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || echo unknown)"
    echo "command=${CMD[*]}"
} >"$RUN/meta.txt"
: >"$RUN/uart.txt"
"${CMD[@]}" >"$RUN/qemu.out" 2>"$RUN/qemu.err" &
QPID=$!
TIMED_OUT=0; SHOTDONE=0; VSEEN=0
for i in $(seq 1 $(( TMO * 10 ))); do
    kill -0 "$QPID" 2>/dev/null || break
    if [ $(( i % 10 )) = 0 ] && grep -qaE "$VERDICT_RE" "$RUN/uart.txt" 2>/dev/null; then
        VSEEN=$(( VSEEN + 1 ))
        # let the firmware finish its report and paint the panel, then (optionally) dump the panel through the monitor
        if [ "$VSEEN" -ge 4 ]; then
            if [ "$SHOT" = 1 ] && [ "$SHOTDONE" = 0 ]; then
                U() { tr -d '\r' <"$RUN/uart.txt"; }
                FB=$(U | sed -n 's/^Watari EL2: framebuffer at \(0x[0-9a-fA-F]*\).*/\1/p' | head -1)
                FW=$(U | sed -n 's/^Watari EL2:   width  = \([0-9]*\).*/\1/p' | head -1)
                FH=$(U | sed -n 's/^Watari EL2:   height = \([0-9]*\).*/\1/p' | head -1)
                FS=$(U | sed -n 's/^Watari EL2:   stride = \([0-9]*\).*/\1/p' | head -1)
                RE=$(U | sed -n 's/^Watari EL2:   RAM end = \(0x[0-9a-fA-F]*\).*/\1/p' | head -1)
                if [ -z "$RE" ] || [ -z "$FB" ] || [ $(( RE )) -gt $(( FB )) ]; then
                    echo "guest RAM end ${RE:-?} is not below the panel base ${FB:-?}: the panel would be guest memory, no screenshot" >"$RUN/shot.log"
                elif [ -n "$FW" ] && [ -n "$FH" ] && [ -n "$FS" ]; then
                    /usr/bin/python3 -I "$HERE/fb2png.py" "$SOCK" "$FB" "$FW" "$FH" "$FS" x8r8g8b8 "$RUN/screen-hold.png" "$RUN/screen-block.png" 400 >"$RUN/shot.log" 2>&1 || echo "shot failed, see $RUN/shot.log" >&2
                else
                    echo "no framebuffer line in the layer log: no screenshot" >"$RUN/shot.log"
                fi
                SHOTDONE=1
            fi
            if [ "$GCASE" = 1 ] && [ "$MONCASE" = 1 ] && [ -n "$SOCK" ]; then
                U() { tr -d '\r' <"$RUN/uart.txt"; }
                case "$CASE" in
                    g-fdt-*)
                        FA=$(U | sed -n 's/.*guest FDT at \(0x[0-9a-fA-F]*\).*/\1/p' | head -1)
                        FZ=$(U | sed -n 's/.*  built, \([0-9]*\) bytes.*/\1/p' | head -1)
                        if [ -n "$FA" ] && [ -n "$FZ" ]; then
                            python3 -I "$HERE/qmon.py" "$SOCK" "pmemsave $(( FA )) $FZ \"/private/tmp/spikbd-guest-$$.dtb\"" >"$RUN/mon.log" 2>&1
                            cp "/private/tmp/spikbd-guest-$$.dtb" "$RUN/guest.dtb" 2>/dev/null; rm -f "/private/tmp/spikbd-guest-$$.dtb"
                        else
                            echo "no 'guest FDT at' or 'built, N bytes' line in the layer log" >"$RUN/mon.log"
                        fi ;;
                    g-stress)
                        # AIC (HF-12 window 0x23b100000): HW_STATE at +0x4200 (level of the input lines), MASK_SET read at +0x4100 (1 = masked): words of 617, 330, 190
                        python3 -I "$HERE/qmon.py" "$SOCK" "xp /1wx 0x23b10424c" "xp /1wx 0x23b104228" "xp /1wx 0x23b104214" \
                            "xp /1wx 0x23b10414c" "xp /1wx 0x23b104128" "xp /1wx 0x23b104114" >"$RUN/mon.log" 2>&1 ;;
                esac
            fi
            break
        fi
    fi
    sleep 0.1
done
# SIGTERM first: QEMU then exits normally and the model prints its counter lines (atexit); SIGKILL only if it does not go
if kill -0 "$QPID" 2>/dev/null; then
    kill "$QPID" 2>/dev/null
    for i in $(seq 1 50); do kill -0 "$QPID" 2>/dev/null || break; sleep 0.1; done
    kill -0 "$QPID" 2>/dev/null && { kill -9 "$QPID" 2>/dev/null; TIMED_OUT=1; }
fi
wait "$QPID" 2>/dev/null
QRC=$?
[ -n "$SOCK" ] && rm -f "$SOCK"
echo "qemu_rc=$QRC" >>"$RUN/meta.txt"; echo "timed_out=$TIMED_OUT" >>"$RUN/meta.txt"
tr -d '\r' <"$RUN/uart.txt" >"$RUN/uart.tmp" && mv "$RUN/uart.tmp" "$RUN/uart.txt"
LOG="$RUN/uart.txt"; ERR="$RUN/qemu.err"

verdict() { echo "CASE $CASE $1 $2"; echo "run: $RUN"; [ "$1" = PASS ]; exit $(( $? )); }
has() { grep -aqF -- "$1" "$LOG"; }
hasre() { grep -aqE -- "$1" "$LOG"; }
# value of "key=N" on the model's exit line that starts with the given prefix (empty when missing)
ctr() { grep -a "^$1 " "$ERR" | grep -a " $2=" | tail -1 | sed -n "s/.* $2=\([0-9-]*\).*/\1/p"; }
spi() { ctr WM1-SPI3 "$1"; }
dev() { ctr WM1-SPIDEV "$1"; }
pinap() { grep -a '^WM1-PINAP ' "$ERR" | tail -1 | sed -n 's/.* writes=\([0-9]*\).*/\1/p'; }
pinnub() { grep -a '^WM1-PINNUB ' "$ERR" | tail -1 | sed -n 's/.* writes=\([0-9]*\).*/\1/p'; }
HYP="$(grep -a '^WM1-HYP ' "$ERR" | sed 's/^WM1-HYP //' | tr '\n' ';')"
SUMMARY="spi3 writes=$(spi writes) xfers=$(spi xfers) viol(setup/hold/inactive/rwchg)=$(spi cs_viol_setup)/$(spi cs_viol_hold)/$(spi cs_viol_inactive)/$(spi viol_rwchg); dev boot=$(dev boot) requests=$(dev requests) replies=$(dev replies) keys_sent=$(dev keys_sent); pinap=$(pinap) pinnub=$(pinnub); hyp: $HYP"

# every case that lets the firmware run: the model's counter lines exist, no layer FATAL, no guest abort
common() {
    has "Watari EL2: FATAL" && verdict FAIL "a FATAL line in the layer log: $(grep -aF 'FATAL' "$LOG" | head -1)"
    has "unhandled guest data abort" && verdict FAIL "a guest abort (an access the layer refused)"
    [ -n "$(spi writes)" ] || verdict FAIL "no 'WM1-SPI3 writes=' counter line in qemu.err (QEMU killed hard, or a QEMU without patch 0012)"
    [ "$TIMED_OUT" = 0 ] || verdict FAIL "QEMU had to be killed (hang after the verdict?)"
}
# the verdict was reached (a hang is a FAIL)
reached() { grep -qaE "$VERDICT_RE" "$LOG" || verdict FAIL "no verdict line within ${TMO}s (hang): $SUMMARY"; }
# the key echo of the firmware: the letters of the "key 0x.. c" lines
echo_letters() { sed -n 's/^.*key 0x[0-9a-fA-F]* \(.\).*$/\1/p' "$LOG" | tr -d '\n ' | tr 'A-Z' 'a-z'; }
normal_checks() {
    common; reached
    has "SPIKBD: reset ok" || verdict FAIL "no 'SPIKBD: reset ok' (see $LOG): $SUMMARY"
    has "SPIKBD: pinfunc ok" || verdict FAIL "no 'pinfunc ok' (a QEMU without patch 0014 resets the SPI3 pins to 0)"
    has "disc boot ok" || verdict FAIL "no 'disc boot ok'"
    has "desc kbd" || verdict FAIL "no 'desc kbd' line"
    has "idle ok" || verdict FAIL "no 'idle ok'"
    hasre "poll done writes=" || verdict FAIL "no 'poll done writes=' line"
    L="$(echo_letters)"
    case "$L" in *watariboot*) ;; *) verdict FAIL "key echo is '$L', expected the phrase 'watariboot' (letters of 'watari boot'): $SUMMARY" ;; esac
    [ "$(dev power_on)" -ge 1 ] 2>/dev/null || verdict FAIL "the device was never powered on (power_on=$(dev power_on))"
    [ "$(dev boot)" -ge 1 ] 2>/dev/null || verdict FAIL "no boot packet was sent"
    [ "$(dev requests)" -ge 3 ] 2>/dev/null || verdict FAIL "fewer than 3 requests reached the device (requests=$(dev requests))"
    # a correct driver never overflows, underruns, reads short, writes short, loses a write, sends a bad crc, clocks without CS or reads an empty queue, and obeys every contract and time of the DTS/driver
    for k in tx_overflow rx_underrun no_cs_xfers cs_viol_setup cs_viol_hold cs_viol_inactive viol_rwchg viol_cfg viol_clk viol_notready viol_req; do
        [ "$(spi $k)" = 0 ] || verdict FAIL "$k=$(spi $k), expected 0 ($SUMMARY)"
    done
    for k in short_reads short_writes dropped bad_crc_rx empty_reads; do
        [ "$(dev $k)" = 0 ] || verdict FAIL "$k=$(dev $k), expected 0 ($SUMMARY)"
    done
}

case "$JUDGE" in
    off)
        common
        has "Watari EL2: eret to the guest" || verdict FAIL "the layer never handed over to the guest (hang or early stop): $(grep -a 'Watari EL2' "$LOG" | tail -1)"
        [ "$TIMED_OUT" = 0 ] || verdict FAIL "QEMU did not end by itself"
        has "SPI win" && verdict FAIL "'SPI win' in the layer log with no wel2.spi token"
        [ "$(spi writes)" = 0 ] && [ "$(pinap)" = 0 ] && [ "$(pinnub)" = 0 ] || verdict FAIL "a guest write reached SPI3 or a pin controller: $SUMMARY"
        hasre "SPIKBD:.*(reset ok|disc boot ok)" && verdict FAIL "the firmware ran the keyboard with the layer mode off"
        verdict PASS "layer mode off: no SPI window line, no SPI3/pin write, no FATAL ($SUMMARY)" ;;
    self)
        has "SPIPROBE: ABORT" && verdict FAIL "the probe took an abort (the model is missing or an address is wrong): $(grep -aF 'SPIPROBE: ABORT' "$LOG" | head -1)"
        has "SPIPROBE: done" || verdict FAIL "no 'SPIPROBE: done' line within ${TMO}s"
        [ -n "$(spi writes)" ] || verdict FAIL "no model counter line in qemu.err"
        O() { sed -n "s/^SPIPROBE: OBS $1=\(.*\)\$/\1/p" "$LOG" | tail -1; }
        F="$(grep -a 'SPIPROBE: CHECK .* FAIL' "$LOG" | sed 's/SPIPROBE: CHECK //; s/ FAIL//' | tr '\n' ' ')"
        OBSALL="depth=$(O depth) rxpop=$(O rxpop) boot-crc=$(O boot-crc) ready-idle=$(O ready-idle) boot-ready=$(O boot-ready) status=$(O status) typed='$(O typed)' aic617=$(O aic617-on)/$(O aic617-off) aic330=$(O aic330) viol-byte0=$(O viol-byte0)"
        case "$CASE" in
            self-default)
                [ -z "$F" ] || verdict FAIL "checks failed: $F ($OBSALL)"
                [ "$(O depth)" = 10 ] && [ "$(O typed)" = "watari boot" ] && [ "$(O status)" = ac2768d5 ] && [ "$(O viol-byte0)" = 00 ] || verdict FAIL "observations: $OBSALL"
                [ "$(spi cs_viol_setup)" -ge 1 ] && [ "$(spi cs_viol_inactive)" -ge 1 ] || verdict FAIL "the probe's deliberate violations were not counted: $SUMMARY"
                [ "$(spi cs_viol_hold)" -ge 1 ] && [ "$(spi viol_rwchg)" = 0 ] || verdict FAIL "hold violation missing or an rw-gap violation the probe did not make: $SUMMARY" ;;
            self-depth8)      [ "$(O depth)" = 08 ] || verdict FAIL "depth=$(O depth), expected 08" ;;
            self-depth32)     [ "$(O depth)" = 20 ] || verdict FAIL "depth=$(O depth), expected 20" ;;
            self-nopop)       [ "$(O rxpop)" = 0 ] && [ "$(O boot-crc)" = bad ] || verdict FAIL "rxpop=$(O rxpop) boot-crc=$(O boot-crc), expected 0 and bad" ;;
            self-stuck)       case " $F " in *" boot-xfer "*) ;; *) verdict FAIL "boot-xfer did not fail ($OBSALL)" ;; esac ;;
            self-xmodem|self-modbus) [ "$(O boot-crc)" = bad ] || verdict FAIL "boot-crc=$(O boot-crc), expected bad" ;;
            self-ready-high)  [ "$(O ready-idle)" = 0 ] || verdict FAIL "ready-idle=$(O ready-idle), expected 0" ;;
            self-silent-boot) [ "$(O boot-ready)" = 0 ] || verdict FAIL "boot-ready=$(O boot-ready), expected 0" ;;
            self-strict)      [ "$(O viol-byte0)" = ff ] && [ "$(spi cs_viol_setup)" -ge 1 ] || verdict FAIL "viol-byte0=$(O viol-byte0), cs_viol_setup=$(spi cs_viol_setup), expected ff and >= 1" ;;
            self-slow)        [ "$(O boot-ready)" = 1 ] && [ -z "$(O typed)" ] || verdict FAIL "boot-ready=$(O boot-ready) typed='$(O typed)', expected 1 and empty" ;;
            self-boot8)       [ "$(O typed)" = "watari boot" ] && [ "$(O kbd-desc-len)" = 003f ] || verdict FAIL "typed='$(O typed)' kbd-desc-len=$(O kbd-desc-len), expected 'watari boot' and 003f" ;;
        esac
        verdict PASS "model self-check: $OBSALL; failed checks: ${F:-none}" ;;
    probe)
        common; reached
        hasre "SPIKBD: probe pin enable 195 pinctrl_ap level=" || verdict FAIL "no 'probe pin enable 195 pinctrl_ap level=' line"
        has "SPIKBD: probe pinfunc ok" || verdict FAIL "no 'probe pinfunc ok' (a QEMU without patch 0014 resets the SPI3 pins to 0)"
        has "SPIKBD: probe done writes=0" || verdict FAIL "no 'SPIKBD: probe done writes=0' line"
        [ "$(spi writes)" = 0 ] && [ "$(pinap)" = 0 ] && [ "$(pinnub)" = 0 ] || verdict FAIL "a guest write reached the model in probe mode: $SUMMARY"
        verdict PASS "probe done, writes=0 on SPI3 and both pin controllers: $(grep -aE 'SPIKBD: probe pin enable' "$LOG" | head -1 | sed 's/^.*SPIKBD: //')" ;;
    fatal:*)
        W="${JUDGE#fatal:}"
        has "Watari EL2: FATAL: " || verdict FAIL "no FATAL line (see $LOG)"
        grep -aF "FATAL:" "$LOG" | grep -q "$W" || verdict FAIL "the FATAL line does not name '$W': $(grep -aF 'FATAL:' "$LOG" | head -1)"
        has "SPIKBD:" && verdict FAIL "the firmware ran after a FATAL"
        verdict PASS "refused at boot: $(grep -aF 'FATAL:' "$LOG" | head -1 | sed 's/^.*FATAL: //')" ;;
    normal|normal_nocs|normal_nubro|normal_irq0|echo)
        normal_checks
        [ "$JUDGE" = normal_nubro ] && { [ "$(pinnub)" = 0 ] || verdict FAIL "the firmware wrote pinctrl_nub $(pinnub) times (the ready pin must be read only)"; }
        [ "$JUDGE" = normal_irq0 ] && { [ "$(spi irq_rises)" = 0 ] || verdict FAIL "the SPI3 line rose $(spi irq_rises) times in poll mode"; }
        [ "$JUDGE" = echo ] && [ "$SHOT" = 1 ] && { [ -s "$RUN/screen-hold.png" ] || verdict FAIL "no screenshot (see $RUN/shot.log)"; }
        N=" (enable pulse violations viol_enable=$(spi viol_enable): judged only by s7-enable-pulse; all other contract and chip select violation counters 0; ready pin reads without INPUT_ENABLE: $(grep -a "^WM1-PINNUB " "$ERR" | tail -1 | sed -n "s/.*reads_without_input_enable=\([0-9]*\).*/\1/p"), report only)"
        verdict PASS "poll run complete, echo '$(echo_letters)'; $SUMMARY$N" ;;
    fallback:*)
        W="${JUDGE#fallback:}"; N="${W#*:}"; W="${W%:*}"
        common; reached
        has "timeout $W" || verdict FAIL "no 'timeout $W' line (see $LOG); firmware lines: $(grep -a 'SPIKBD:' "$LOG" | head -4 | tr '\n' '|')"
        has "FALLBACK: discovery FAILED" || verdict FAIL "no FALLBACK line"
        has "disc report-desc ok" && verdict FAIL "discovery went through although the device was silent"
        L="$(echo_letters)"
        case "$L" in *watariboot*) ;; *) verdict FAIL "fallback echo is '$L', expected 'watariboot' (a QEMU without patch 0015 never types here): $SUMMARY" ;; esac
        has "FALLBACK end (discovery FAILED)" || verdict FAIL "no 'FALLBACK end' line"
        [ "$(dev requests)" = "$N" ] || verdict FAIL "requests=$(dev requests), expected $N: the fallback must send none"
        hasre "poll done writes=" || verdict FAIL "no 'poll done writes=' line"
        verdict PASS "timeout $W, fallback echo '$L', requests=$N; discovery stays failed; $SUMMARY" ;;
    id1)
        normal_checks
        has "layout from the descriptor: report id 1, length 9" || verdict FAIL "no 'layout from the descriptor: report id 1, length 9' line (firmware lines: $(grep -a 'SPIKBD:' "$LOG" | sed -n 20,26p | tr '\n' '|'))"
        has "layout not confirmed" && verdict FAIL "the layout was not confirmed although the descriptor has one"
        hasre "SPIKBD: report 01 00 00 1a" || verdict FAIL "the raw report of 'w' (usage 0x1a) is missing"
        verdict PASS "report id 1 keyboard decoded: $(grep -aF 'layout from the descriptor' "$LOG" | head -1 | sed 's/^.*SPIKBD: //'); $(grep -ac 'SPIKBD: report 01' "$LOG") raw report lines; echo '$(echo_letters)'; $(grep -aF 'echo done' "$LOG" | head -1 | sed 's/^.*SPIKBD: //')" ;;
    gfault:*)
        B="${JUDGE#gfault:}"
        has "SPIG: read spi3.fifostat=" || verdict FAIL "the guest did not even read the windows (see $LOG): $(grep -a 'Watari EL2: FATAL\|halted' "$LOG" | head -1)"
        has "SPIG: writing 1" || verdict FAIL "the guest never reached the write"
        has "SPIG: write 1 done" && verdict FAIL "the write to the $B window was ACCEPTED (it must be read only here)"
        hasre "Watari EL2: (halted|FATAL)|Watari EL2: unhandled guest data abort" || verdict FAIL "no halt, no fatal report: the layer did not stop (lines: $(grep -a 'Watari EL2' "$LOG" | tail -3 | tr '\n' '|'))"
        W1="$(echo "$GDEF" | sed -n 's/.*-DW1=0x\([0-9a-f]*\)ULL.*/\1/p')"
        IPA="$(sed -n 's/^  IPA       = 0x0*\([0-9a-f]*\)$/\1/p' "$LOG" | head -1)"
        ESR="$(sed -n 's/^  ESR_EL2  = 0x0*\([0-9a-f]*\)$/\1/p' "$LOG" | head -1)"
        [ -n "$IPA" ] && [ -n "$ESR" ] || verdict FAIL "no IPA or ESR_EL2 line in the layer's abort report"
        [ $(( 0x$IPA >> 14 )) = $(( 0x$W1 >> 14 )) ] || verdict FAIL "the faulting IPA 0x$IPA is not in the 16 KB page of the write (0x$W1)"
        [ $(( (0x$ESR >> 26) & 0x3f )) = 36 ] || verdict FAIL "ESR_EL2 0x$ESR is not a data abort from a lower EL (EC 0x24)"
        DF=$(( 0x$ESR & 0x3f ))
        [ "$DF" -ge 13 ] && [ "$DF" -le 15 ] || verdict FAIL "ESR_EL2 0x$ESR: DFSC=$DF is not a permission fault (13 to 15)"
        [ $(( (0x$ESR >> 6) & 1 )) = 1 ] || verdict FAIL "ESR_EL2 0x$ESR: not a write (WnR clear)"
        case "$B" in spi3) N="$(spi writes)" ;; pinap) N="$(pinap)" ;; pinnub) N="$(pinnub)" ;; esac
        [ "$N" = 0 ] || verdict FAIL "the model's write counter of $B is $N, expected 0"
        [ "$(spi writes)$(pinap)$(pinnub)" = 000 ] || verdict FAIL "a write reached some block: $SUMMARY"
        verdict PASS "write to $B refused: stage-2 permission fault (DFSC $DF, ESR_EL2 0x$ESR) at IPA 0x$IPA, layer stopped: $(grep -aE 'Watari EL2: (halted|FATAL|unhandled guest data abort)' "$LOG" | head -2 | sed 's/^.*Watari EL2: //' | tr '\n' '|'); model counters spi3/pinap/pinnub = $(spi writes)/$(pinap)/$(pinnub)" ;;
    gaccept:*)
        B="${JUDGE#gaccept:}"
        has "SPIG: read spi3.fifostat=" || verdict FAIL "the guest did not read the windows"
        has "SPIG: write 1 done" || verdict FAIL "the control write to $B was refused (see $LOG): $(grep -a 'Watari EL2: FATAL\|halted' "$LOG" | head -1)"
        has "SPIG: end" || verdict FAIL "the guest did not continue after the write"
        case "$B" in spi3) N="$(spi writes)"; O="$(pinap)$(pinnub)" ;; pinap) N="$(pinap)"; O="$(spi writes)$(pinnub)" ;; esac
        [ "$N" = 1 ] || verdict FAIL "the model's write counter of $B is $N, expected 1"
        [ "$O" = 00 ] || verdict FAIL "another block saw a write: $SUMMARY"
        verdict PASS "control write to $B accepted (counter 1), the guest continued to its end; reads of all three windows worked" ;;
    girq)
        has "SPIG: read spi3.fifostat=" || verdict FAIL "the guest did not read the windows"
        if hasre "wel2.spi=irq refused|irq.*refused|not implemented"; then
            verdict PASS "REPORT: the layer refuses mode irq at boot: $(grep -aE 'refused|not implemented' "$LOG" | head -1 | sed 's/^.*Watari EL2: //')"
        fi
        verdict PASS "REPORT: mode irq accepted by the layer; window lines: $(grep -a 'SPI win' "$LOG" | sed 's/^.*SPI win //' | tr '\n' '|'); guest writes done: $(grep -a 'SPIG: write [0-9] done' "$LOG" | sed 's/^.*SPIG: //' | tr '\n' '|'); halted: $(grep -ac 'Watari EL2: halted' "$LOG"); model counters spi3/pinap/pinnub = $(spi writes)/$(pinap)/$(pinnub)" ;;
    gfdt:*)
        M="${JUDGE#gfdt:}"
        [ -s "$RUN/guest.dtb" ] || verdict FAIL "no guest FDT dump (see $RUN/mon.log and $LOG)"
        dtc -I dtb -O dts "$RUN/guest.dtb" >"$RUN/guest.dts" 2>"$RUN/dtc.log" || verdict FAIL "dtc cannot read the dump (see $RUN/dtc.log)"
        if [ "$M" = off ]; then
            grep -q "watari-spi-kbd" "$RUN/guest.dts" && verdict FAIL "a /watari-spi-kbd node with the mode off"
            verdict PASS "no /watari-spi-kbd node with wel2.spi off ($(wc -l <"$RUN/guest.dts" | tr -d ' ') lines of guest FDT)"
        fi
        awk '/^[ \t]*watari-spi-kbd(@[0-9a-f]+)?[ \t]*\{/{f=1} f{print} f&&/^\t\};/{exit}' "$RUN/guest.dts" >"$RUN/node.dts"
        [ -s "$RUN/node.dts" ] || verdict FAIL "no /watari-spi-kbd node in the guest FDT (mode $M)"
        for pr in reg watari,mode watari,pins watari,gsiv watari,powered watari,regmap; do
            grep -q "$pr" "$RUN/node.dts" || verdict FAIL "node lacks the property $pr"
        done
        grep -q "watari,mode = \"$M\"" "$RUN/node.dts" || verdict FAIL "watari,mode is not \"$M\": $(grep -a 'watari,mode' "$RUN/node.dts")"
        GOLD="$HERE/golden/spi-fdt-$M.dts"
        if [ ! -f "$GOLD" ] && [ -n "${BLESS:-}" ]; then cp "$RUN/node.dts" "$GOLD"; echo "blessed $GOLD" >&2; fi
        [ -f "$GOLD" ] || verdict FAIL "no golden file $GOLD (BLESS=1 writes it from this run after a human review)"
        diff -u "$GOLD" "$RUN/node.dts" >"$RUN/node.diff" || verdict FAIL "the node differs from the golden $GOLD (see $RUN/node.diff)"
        verdict PASS "/watari-spi-kbd node equals the golden $M text ($(wc -l <"$RUN/node.dts" | tr -d ' ') lines; reg, watari,mode, watari,pins, watari,gsiv, watari,powered, watari,regmap present)" ;;
    gstress)
        has "SPIG: end" || verdict FAIL "no 'SPIG: end' line (the layer halted or the guest hung): $(grep -a 'Watari EL2: FATAL\|halted' "$LOG" | head -1)"
        has "Watari EL2: halted" && verdict FAIL "the layer halted under the line stress"
        has "Watari EL2: FATAL" && verdict FAIL "a FATAL line under the line stress"
        EL="$(grep -a 'SPIG: end' "$LOG" | head -1)"
        case "$EL" in *"sync=0 irq=0 other=0"*) ;; *) verdict FAIL "the guest saw exceptions: $EL" ;; esac
        P="$(grep -a '^WM1-SPI3 stress' "$ERR" | sed -n 's/.*pulses=\([0-9]*\) held=\([0-9]\).*/\1 \2/p')"
        [ "${P%% *}" -ge 10000 ] 2>/dev/null && [ "${P##* }" = 1 ] || verdict FAIL "the stress did not finish (pulses/held: '$P'); mon: $(tr '\n' ' ' <"$RUN/mon.log" | cut -c1-200)"
        MV="$(grep -aE '^[0-9a-f]+: 0x[0-9a-f]+' "$RUN/mon.log" | sed 's/^[0-9a-f]*: //' | tr '\n' ' ')"
        set -- $MV
        [ $# = 6 ] || verdict FAIL "could not read the six AIC words from the monitor: '$MV' ($RUN/mon.log)"
        H617=$(( ($1 >> 9) & 1 )); H330=$(( ($2 >> 10) & 1 )); H190=$(( ($3 >> 30) & 1 ))
        M617=$(( ($4 >> 9) & 1 )); M330=$(( ($5 >> 10) & 1 )); M190=$(( ($6 >> 30) & 1 ))
        [ "$H617$H330$H190" = 111 ] || verdict FAIL "the lines were not held high at the AIC (HW_STATE 617/330/190 = $H617/$H330/$H190)"
        [ "$M617$M330$M190" = 111 ] || verdict FAIL "an AIC input is not masked: MASK 617/330/190 = $M617/$M330/$M190 (the layer unmasked it)"
        verdict PASS "PROVEN: after $(echo "$P" | cut -d' ' -f1) pulses of the SPI3 line (AIC 617) and group line 0 of both pin controllers (AIC 330, 190) and a final hold, the AIC shows the three inputs HIGH (HW_STATE) and MASKED (MASK) at the end of the run, the guest (EL1, DAIF unmasked, no GIC set up: $EL) took no interrupt and no fault, the layer neither halted nor printed FATAL. NOT proven: the mask state during every pulse (read once, at the end), delivery with a guest GIC enabled" ;;
    crcboot)
        common; reached
        hasre "SPIKBD: disc dropped packets=[0-9]* bad-crc=[1-9]" || verdict FAIL "no dropped bad-crc packet reported (see $LOG); firmware lines: $(grep -a 'SPIKBD:' "$LOG" | head -3 | tr '\n' '|')"
        has "timeout boot" || verdict FAIL "no 'timeout boot' line (see $LOG)"
        [ -z "$(echo_letters)" ] || verdict FAIL "key echo '$(echo_letters)' although the crc failed"
        verdict PASS "$(grep -aF 'disc dropped' "$LOG" | head -1 | sed 's/^.*SPIKBD: //'), then timeout boot" ;;
    enablepulse)
        common; reached
        [ "$(spi viol_enable)" = 0 ] || verdict FAIL "FINDING: viol_enable=$(spi viol_enable): $(grep -a 'violation: enable low' "$ERR" | head -1 | sed 's/^WM1-SPIDEV //') (the firmware's low pulse of the power-on sequence, the writes at pinctrl_ap 0x30c are in qemu.err)"
        verdict PASS "enable pin held low at least 5 ms" ;;
    timeout:*)
        W="${JUDGE#timeout:}"
        common; reached
        has "timeout $W" || verdict FAIL "no 'timeout $W' line (see $LOG); firmware lines: $(grep -a 'SPIKBD:' "$LOG" | head -4 | tr '\n' '|')"
        [ -z "$(echo_letters)" ] || verdict FAIL "key echo '$(echo_letters)' although the device was silent or the FIFOs stuck"
        if [ "$CASE" = s4-stuck ]; then
            [ "$(spi xfers_done)" = 0 ] && [ "$(spi xfers)" -ge 1 ] || verdict FAIL "stuck FIFOs: xfers=$(spi xfers) xfers_done=$(spi xfers_done), expected started >= 1 and completed 0"
        fi
        verdict PASS "$(grep -aF "timeout $W" "$LOG" | head -1 | sed 's/^.*SPIKBD: //') (xfers=$(spi xfers) completed=$(spi xfers_done))" ;;
    refused:*)
        W="${JUDGE#refused:}"
        common; reached
        [ -z "$(echo_letters)" ] || verdict FAIL "key echo '$(echo_letters)' although the discovery data was wrong"
        case "$W" in
            desc-report-desc) hasre "SPIKBD: desc report-desc" || verdict FAIL "no 'desc report-desc' line (firmware lines: $(grep -a 'SPIKBD:' "$LOG" | tail -4 | tr '\n' '|'))"
                              has "desc kbd" && verdict FAIL "the descriptor was accepted"
                              M="$(grep -aF 'SPIKBD: desc report-desc' "$LOG" | head -1)" ;;
            *) hasre "SPIKBD:.*$W" || verdict FAIL "no '$W' line (firmware lines: $(grep -a 'SPIKBD:' "$LOG" | tail -4 | tr '\n' '|'))"
               M="$(grep -aE "SPIKBD:.*$W" "$LOG" | head -1)" ;;
        esac
        verdict PASS "refused with a diagnostic: ${M#*SPIKBD: }" ;;
    diag)
        common; reached
        if has "desc kbd" && [ -n "$(echo_letters)" ]; then verdict PASS "passed: key echo '$(echo_letters)' ($SUMMARY)"; fi
        hasre "SPIKBD: disc dropped packets=[0-9]* bad-crc=[1-9]" && has "timeout device-info" || verdict FAIL "neither a pass nor a dropped bad crc with 'timeout device-info' (firmware lines: $(grep -a 'SPIKBD:' "$LOG" | tail -4 | tr '\n' '|'))"
        verdict PASS "diagnosed, no retry in this firmware: the bad reply is dropped, timeout device-info (requests=$(dev requests))" ;;
    ends)
        common; reached
        verdict PASS "NOT CLAIMED: the run ended without a hang; firmware lines: $(grep -a 'SPIKBD:' "$LOG" | tail -3 | sed 's/^.*SPIKBD: //' | tr '\n' '|') ($SUMMARY; tx_overflow=$(spi tx_overflow))" ;;
esac
verdict FAIL "no judge"
