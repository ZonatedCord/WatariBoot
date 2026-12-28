#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# T16g: host test of the firmware guard of tools/m3a/build-m1-payload.sh for the declared fallbacks (--fallback-efi e4= / e1=).
# It fabricates tiny stand-in firmware files (an arm64 Image header, no EDK2 code) with build manifests in the format of
# tools/build-edk2-m1.sh and checks which combinations the bundle script accepts. The guard runs before any build, so the refusals
# are instant; the one accepting run builds a whole bundle (layer, guest, host tools; about a minute). Output goes under $WATARI_DATA,
# removed on exit. No download, no install, no device.
#   tools/m3a/test_fallback_guard.sh        (needs: source tools/env.sh, dtc, Homebrew llvm)
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
[ -n "${WATARI_DATA:-}" ] || { echo "FAIL: source tools/env.sh first (WATARI_DATA)"; exit 2; }
T="$(mktemp -d "$WATARI_DATA/guardtest.XXXXXX")"
trap 'rm -rf "$T"' EXIT
PASS=0; FAIL=0
ok()  { PASS=$((PASS + 1)); echo "ok   $1"; }
bad() { FAIL=$((FAIL + 1)); echo "FAIL $1"; }

# a stand-in firmware: 64 KiB, arm64 Image magic at 0x38, image_size (offset 16) = file size; $1 = file, $2 = a byte to make files differ
mkfd() {
    python3 -I - "$1" "$2" <<'EOF'
import struct, sys
d = bytearray(0x10000)
struct.pack_into("<QQ", d, 8, 0x80000, len(d))
d[0x38:0x3c] = b"ARM\x64"
d[0x100] = int(sys.argv[2])
open(sys.argv[1], "wb").write(bytes(d))
EOF
}
# a manifest: file, model, bench, ramdisk, bgr8, tag, pcd, dirty, commit
mkman() {
    local sha; sha="$(shasum -a 256 "$1" | cut -d' ' -f1)"
    { echo "model=$2"; echo "bench=$3"; echo "ramdisk_standin=$4"; echo "bgr8=$5"; echo "target=DEBUG"; echo "build_tag=$6"
      echo "build_pcd=$7"; echo "commit=$9"; echo "dirty=$8"; echo "fd_size=65536"; echo "fd_sha256=$sha"; } > "$1.build.txt"
}
C=1111111111111111111111111111111111111111
mkfd "$T/main.fd" 1;   mkman "$T/main.fd" j293 0 0 1 "" "" 0 $C
mkfd "$T/e4.fd" 2;     mkman "$T/e4.fd" j293-e4 0 0 1 e4 "" 0 $C
mkfd "$T/e1.fd" 3;     mkman "$T/e1.fd" j293-e1 0 0 1 e1 "" 0 $C

# run the script into a fresh dir; $1 = label, then the arguments; WATARI_M1_EFI is main.fd unless FIRM is set
run() {
    local out="$T/out-$RANDOM"; mkdir -p "$out"
    OUTTXT="$(WATARI_M1_EFI="${FIRM:-$T/main.fd}" "$HERE/build-m1-payload.sh" "$@" "$out" 2>&1)"; RC=$?
    OUT="$out"
}
refuse() {   # $1 label, $2 expected text; arguments after: run's
    local label="$1" want="$2"; shift 2
    run "$@"
    if [ "$RC" != 0 ] && echo "$OUTTXT" | grep -q "$want" && [ ! -e "$OUT/bundle" ]; then ok "refused: $label"; else bad "refused: $label (rc=$RC, wanted '$want')"; echo "$OUTTXT" | tail -3; fi
}

# 1. argument errors
refuse "unknown fallback name e8" "expected e4=<file> or e1=<file>" --fallback-efi "e8=$T/e4.fd"
refuse "plain file without NAME=" "expected e4=<file> or e1=<file>" --fallback-efi "$T/e4.fd"
refuse "e4 given twice" "given twice" --fallback-efi "e4=$T/e4.fd" --fallback-efi "e4=$T/e4.fd"
refuse "fallback file missing" "is not a file" --fallback-efi "e4=$T/nope.fd"

# 2. the manifest of each fallback
mkfd "$T/x.fd" 4
mkman "$T/x.fd" j293 0 0 1 e4 "" 0 $C;        refuse "plain j293 model as the e4 fallback" "model is 'j293', not j293-e4" --fallback-efi "e4=$T/x.fd"
mkman "$T/x.fd" j293-e1 0 0 1 e4 "" 0 $C;     refuse "e1 model in the e4 slot" "not j293-e4" --fallback-efi "e4=$T/x.fd"
mkman "$T/x.fd" j293-e4 1 0 1 e4 "" 0 $C;     refuse "bench build" "is a --bench build" --fallback-efi "e4=$T/x.fd"
mkman "$T/x.fd" j293-e4 0 1 1 e4 "" 0 $C;     refuse "RAM-disk stand-in build" "RAM-disk bench build\|--ramdisk bench build" --fallback-efi "e4=$T/x.fd"
mkman "$T/x.fd" j293-e4 0 0 1 t16be4 "" 0 $C; refuse "other build tag" "build tag is 't16be4', expected 'e4'" --fallback-efi "e4=$T/x.fd"
mkman "$T/x.fd" j293-e4 0 0 1 "" "" 0 $C;     refuse "no build tag" "build tag is '', expected 'e4'" --fallback-efi "e4=$T/x.fd"
mkman "$T/x.fd" j293-e4 0 0 1 e4 "gX.PcdY=0" 0 $C; refuse "PCD override" "WATARI_M1_BUILD_PCD" --fallback-efi "e4=$T/x.fd"
mkman "$T/x.fd" j293-e4 0 0 0 e4 "" 0 $C;     refuse "bgr8 differs from the main firmware" "bgr8=0 differs" --fallback-efi "e4=$T/x.fd"
mkman "$T/x.fd" j293-e4 0 0 1 e4 "" 1 $C;     refuse "dirty tree" "dirty tree" --fallback-efi "e4=$T/x.fd"
mkman "$T/x.fd" j293-e4 0 0 1 e4 "" 0 unknown; refuse "no commit" "no commit in the manifest" --fallback-efi "e4=$T/x.fd"
mkman "$T/x.fd" j293-e4 0 0 1 e4 "" 0 $C; printf 'X' | dd of="$T/x.fd" bs=1 seek=300 conv=notrunc 2>/dev/null
refuse "edited after its manifest (SHA-256)" "SHA-256 differs" --fallback-efi "e4=$T/x.fd"
rm -f "$T/x.fd.build.txt";                   refuse "no manifest" "no build manifest" --fallback-efi "e4=$T/x.fd"

# 3. the main firmware keeps its guard, and the overrides do not mix with fallbacks
FIRM="$T/e4.fd" refuse "a fallback build as the MAIN firmware" "model is 'j293-e4', not j293\|looks like a bench/tagged" --fallback-efi "e1=$T/e1.fd"
mkfd "$T/bench-main.fd" 5; mkman "$T/bench-main.fd" j293 1 0 1 "" "" 0 $C
FIRM="$T/bench-main.fd" refuse "a bench build as the main firmware, fallbacks declared" "is a --bench build" --fallback-efi "e4=$T/e4.fd"
WATARI_M1_EFI_ALLOW_BENCH=1 refuse "bench override (env) with fallbacks" "not together with WATARI_M1_EFI_ALLOW_BENCH" --fallback-efi "e4=$T/e4.fd"
WATARI_NO_EDK2=1 refuse "WATARI_NO_EDK2 with fallbacks" "needs the main EDK2 image" --fallback-efi "e4=$T/e4.fd"

# 3b. watari-spi-kbd K-8: the --spikbd test firmwares need their own switches; a g2 build needs a second one; neither can be a fallback
mkfd "$T/sk.fd" 6; mkman "$T/sk.fd" j293 0 0 1 "" "" 0 $C; { echo "spikbd=1"; echo "spikbd_g2=0"; echo "spikbd_words=0"; } >> "$T/sk.fd.build.txt"
# the sha is of the .fd only, so appending to the manifest keeps it valid
FIRM="$T/sk.fd" refuse "--spikbd firmware without WATARI_M1_SPIKBD_OK" "is a --spikbd TEST build"
FIRM="$T/sk.fd" WATARI_M1_SPIKBD_G2_OK=1 refuse "--spikbd firmware with only the G2 switch" "is a --spikbd TEST build"
mkfd "$T/sg.fd" 7; mkman "$T/sg.fd" j293 0 0 1 "" "" 0 $C; { echo "spikbd=1"; echo "spikbd_g2=1"; echo "spikbd_words=0"; echo "spikbd_refclk_hz=1"; echo "spikbd_bus_hz=1"; } >> "$T/sg.fd.build.txt"
FIRM="$T/sg.fd" refuse "--spikbd-g2 firmware without any switch" "is a --spikbd TEST build"
FIRM="$T/sg.fd" WATARI_M1_SPIKBD_OK=1 refuse "--spikbd-g2 firmware with the spikbd switch but not the G2 one" "is a --spikbd-g2 TEST build"
mkfd "$T/fbs.fd" 8; mkman "$T/fbs.fd" j293-e4 0 0 1 e4 "" 0 $C; { echo "spikbd=1"; echo "spikbd_g2=0"; } >> "$T/fbs.fd.build.txt"
refuse "a --spikbd build as a fallback" "a --spikbd test build cannot be a fallback" --fallback-efi "e4=$T/fbs.fd"
mkfd "$T/fbg.fd" 9; mkman "$T/fbg.fd" j293-e4 0 0 1 e4 "" 0 $C; { echo "spikbd=0"; echo "spikbd_g2=1"; } >> "$T/fbg.fd.build.txt"
refuse "a --spikbd-g2 build as a fallback" "a --spikbd-g2 test build cannot be a fallback" --fallback-efi "e4=$T/fbg.fd"
mkfd "$T/pl.fd" 10; mkman "$T/pl.fd" j293 0 0 1 "" "" 0 $C; { echo "spikbd=0"; echo "spikbd_g2=0"; } >> "$T/pl.fd.build.txt"
FIRM="$T/pl.fd" WATARI_NO_EDK2=0 run; [ "$RC" = 0 ] && ok "a production manifest with spikbd=0 passes" || { bad "spikbd=0 manifest refused"; echo "$OUTTXT" | tail -3; }
FIRM="$T/sk.fd" WATARI_M1_SPIKBD_OK=1 run; [ "$RC" = 0 ] && echo "$OUTTXT" | grep -q "NOTE: --spikbd test firmware" && ok "--spikbd firmware with WATARI_M1_SPIKBD_OK=1 is bundled, with a NOTE" || { bad "--spikbd with the switch not bundled"; echo "$OUTTXT" | tail -3; }
FIRM="$T/sg.fd" WATARI_M1_SPIKBD_OK=1 WATARI_M1_SPIKBD_G2_OK=1 run; [ "$RC" = 0 ] && echo "$OUTTXT" | grep -q "NOTE: --spikbd-g2 test firmware" && ok "--spikbd-g2 firmware with both switches is bundled, with a NOTE" || { bad "--spikbd-g2 with both switches not bundled"; echo "$OUTTXT" | tail -3; }

# 3b'. watari-spi-kbd K-19: the --spikbd-win firmware (gate G4) has its own switch, refuses placeholder clocks, is never a fallback
win() { mkfd "$T/$1.fd" "$2"; mkman "$T/$1.fd" j293 0 0 1 "" "" 0 $C; printf "$3" >> "$T/$1.fd.build.txt"; }
win sw 40 'spikbd=0\nspikbd_g2=0\nspikbd_win=1\nspikbd_inputs=measured\n'
FIRM="$T/sw.fd" refuse "--spikbd-win firmware without WATARI_M1_SPIKBD_WIN_OK" "is a --spikbd-win TEST build"
FIRM="$T/sw.fd" WATARI_M1_SPIKBD_OK=1 WATARI_M1_SPIKBD_G2_OK=1 refuse "--spikbd-win firmware with only the other keyboard switches" "is a --spikbd-win TEST build"
win swp 41 'spikbd=0\nspikbd_win=1\nspikbd_inputs=placeholder\n'
FIRM="$T/swp.fd" WATARI_M1_SPIKBD_WIN_OK=1 refuse "--spikbd-win firmware with placeholder clocks" "spikbd_inputs='placeholder'"
win swn 42 'spikbd=0\nspikbd_win=1\n'
FIRM="$T/swn.fd" WATARI_M1_SPIKBD_WIN_OK=1 refuse "--spikbd-win firmware without spikbd_inputs" "spikbd_inputs=''"
win swb 43 'spikbd=1\nspikbd_win=1\nspikbd_inputs=measured\n'
FIRM="$T/swb.fd" WATARI_M1_SPIKBD_WIN_OK=1 WATARI_M1_SPIKBD_OK=1 refuse "spikbd_win=1 together with spikbd=1" "inconsistent"
win swd 44 'spikbd_win=1\nspikbd_inputs=placeholder\nspikbd_inputs=measured\n'
FIRM="$T/swd.fd" WATARI_M1_SPIKBD_WIN_OK=1 refuse "conflicting spikbd_inputs lines" "conflicting spikbd_inputs"
mkfd "$T/fbw.fd" 45; mkman "$T/fbw.fd" j293-e4 0 0 1 e4 "" 0 $C; echo "spikbd_win=1" >> "$T/fbw.fd.build.txt"
refuse "a --spikbd-win build as a fallback" "a --spikbd-win test build cannot be a fallback" --fallback-efi "e4=$T/fbw.fd"
WATARI_M1_SPIKBD_WIN_OK=1 refuse "a --spikbd-win build as a fallback, with its switch" "a --spikbd-win test build cannot be a fallback" --fallback-efi "e4=$T/fbw.fd"
FIRM="$T/sw.fd" WATARI_M1_SPIKBD_WIN_OK=1 run
[ "$RC" = 0 ] && echo "$OUTTXT" | grep -q "NOTE: --spikbd-win test firmware" && grep -qx "spikbd_win=1" "$OUT/bundle/WATARI_M1_EFI.fd.build.txt" && ok "--spikbd-win firmware with its switch: bundled, with a NOTE, manifest keeps spikbd_win=1" || { bad "--spikbd-win not bundled"; echo "$OUTTXT" | tail -3; }

# 3c. watari-usb G3: the --usbg3 test firmware needs its own switch, switches the layer to the G3 build, is never a fallback; without it
# the chain layer of a bundle never carries the G3 marker (so watari-load.py refuses --usb dma)
mkfd "$T/g3.fd" 11; mkman "$T/g3.fd" j293 0 0 1 "" "" 0 $C; echo "usbg3=1" >> "$T/g3.fd.build.txt"
FIRM="$T/g3.fd" refuse "--usbg3 firmware without WATARI_M1_USBG3_OK" "is a --usbg3 TEST build"
FIRM="$T/g3.fd" WATARI_M1_USBHOST_OK=1 refuse "--usbg3 firmware with only the G2 switch" "is a --usbg3 TEST build"
mkfd "$T/fbu.fd" 12; mkman "$T/fbu.fd" j293-e4 0 0 1 e4 "" 0 $C; echo "usbg3=1" >> "$T/fbu.fd.build.txt"
refuse "a --usbg3 build as a fallback" "a --usbg3 test build cannot be a fallback" --fallback-efi "e4=$T/fbu.fd"
FIRM="$T/g3.fd" WATARI_M1_USBG3_OK=1 run
[ "$RC" = 0 ] && grep -qa "WEL2-USB-G3-TEST-BUILD" "$OUT/bundle/wel2-chain.bin" && ok "--usbg3 with the switch: bundled with the G3 test layer" || { bad "--usbg3 bundle"; echo "$OUTTXT" | tail -3; }
WATARI_M1_USBG3_OK=1 run
[ "$RC" = 0 ] && ! grep -qa "WEL2-USB-G3-TEST-BUILD" "$OUT/bundle/wel2-chain.bin" && ok "production firmware, even with the switch: production layer (no G3 marker)" || { bad "production bundle carries the G3 layer"; echo "$OUTTXT" | tail -3; }

# SUSPHY trial: a second switch on top of the G2 one, needs usbhost=1, never a fallback
mkfd "$T/su.fd" 21; mkman "$T/su.fd" j293 0 0 1 "" "" 0 $C; printf 'usbhost=1\nusbhost_susphy_trial=1\n' >> "$T/su.fd.build.txt"
FIRM="$T/su.fd" refuse "susphy trial firmware without any switch" "is a --usbhost TEST build"
FIRM="$T/su.fd" WATARI_M1_USBHOST_OK=1 refuse "susphy trial firmware with only the G2 switch" "is a --usbhost-susphy-trial TEST build"
FIRM="$T/su.fd" WATARI_M1_USBHOST_SUSPHY_OK=1 refuse "susphy trial firmware with only the trial switch" "is a --usbhost TEST build"
mkfd "$T/su0.fd" 22; mkman "$T/su0.fd" j293 0 0 1 "" "" 0 $C; echo "usbhost_susphy_trial=1" >> "$T/su0.fd.build.txt"
FIRM="$T/su0.fd" WATARI_M1_USBHOST_SUSPHY_OK=1 refuse "usbhost_susphy_trial=1 without usbhost=1" "without usbhost=1"
mkfd "$T/fbsu.fd" 23; mkman "$T/fbsu.fd" j293-e4 0 0 1 e4 "" 0 $C; echo "usbhost_susphy_trial=1" >> "$T/fbsu.fd.build.txt"
refuse "a susphy trial build as a fallback" "a --usbhost-susphy-trial test build cannot be a fallback" --fallback-efi "e4=$T/fbsu.fd"
FIRM="$T/su.fd" WATARI_M1_USBHOST_OK=1 WATARI_M1_USBHOST_SUSPHY_OK=1 run
[ "$RC" = 0 ] && echo "$OUTTXT" | grep -q -- "--usbhost-susphy-trial test firmware" && grep -qx "usbhost_susphy_trial=1" "$OUT/bundle/WATARI_M1_EFI.fd.build.txt" && ok "susphy trial firmware with both switches: bundled, manifest carries the field" || { bad "susphy trial bundle"; echo "$OUTTXT" | tail -3; }

# 3d. watari-usb G5 U-33: the --usbboot firmware needs its own switch, is never a fallback, and its manifest (usbboot=1) reaches the bundle
# unchanged (U-36 reads it there); a production manifest with usbboot=0 is bundled with usbboot=0.
mkfd "$T/ub.fd" 13; mkman "$T/ub.fd" j293 0 0 1 "" "" 0 $C; printf 'usbboot=1\nusbwrite=0\n' >> "$T/ub.fd.build.txt"
FIRM="$T/ub.fd" refuse "--usbboot firmware without WATARI_M1_USBBOOT_OK" "is a --usbboot TEST build"
FIRM="$T/ub.fd" WATARI_M1_USBG3_OK=1 WATARI_M1_SPIKBD_OK=1 refuse "--usbboot firmware with other gates' switches" "is a --usbboot TEST build"
mkfd "$T/fbub.fd" 14; mkman "$T/fbub.fd" j293-e4 0 0 1 e4 "" 0 $C; echo "usbboot=1" >> "$T/fbub.fd.build.txt"
refuse "a --usbboot build as a fallback" "a --usbboot test build cannot be a fallback" --fallback-efi "e4=$T/fbub.fd"
FIRM="$T/ub.fd" WATARI_M1_USBBOOT_OK=1 run
[ "$RC" = 0 ] && echo "$OUTTXT" | grep -q "USB SSDT _CID/_CCA are PLACEHOLDERS" && ok "--usbboot firmware without usb_inputs=decided: loud placeholder NOTE (not refused)" || bad "placeholder NOTE missing"
[ "$RC" = 0 ] && echo "$OUTTXT" | grep -q "NOTE: --usbboot test firmware" && grep -qx "usbboot=1" "$OUT/bundle/WATARI_M1_EFI.fd.build.txt" && grep -qa "WEL2-USB-G3-TEST-BUILD" "$OUT/bundle/wel2-chain.bin" && ok "--usbboot firmware with the switch: bundled, manifest carries usbboot=1, G3 test layer (issue 114)" || { bad "--usbboot bundle"; echo "$OUTTXT" | tail -3; }
mkfd "$T/ubd.fd" 16; mkman "$T/ubd.fd" j293 0 0 1 "" "" 0 $C; printf 'usbboot=1\nusbwrite=0\nusb_inputs=decided\nusb_cid=PNP0D10\nusb_cca=1\n' >> "$T/ubd.fd.build.txt"
FIRM="$T/ubd.fd" WATARI_M1_USBBOOT_OK=1 run
[ "$RC" = 0 ] && ! echo "$OUTTXT" | grep -q "PLACEHOLDERS" && ok "--usbboot firmware with usb_inputs=decided: no placeholder note" || bad "decided manifest still noted as placeholder"
# U-38: the --usbwrite firmware needs a SECOND switch, needs usbboot=1, is never a fallback; an old manifest without the field is usbwrite=0.
mkfd "$T/uw.fd" 17; mkman "$T/uw.fd" j293 0 0 1 "" "" 0 $C; printf 'usbboot=1\nusbwrite=1\nusbwrite_mib=1024\n' >> "$T/uw.fd.build.txt"
FIRM="$T/uw.fd" WATARI_M1_USBBOOT_OK=1 refuse "--usbwrite firmware without WATARI_M1_USBWRITE_OK" "is a --usbwrite TEST build"
FIRM="$T/uw.fd" WATARI_M1_USBWRITE_OK=1 refuse "--usbwrite firmware without WATARI_M1_USBBOOT_OK" "is a --usbboot TEST build"
FIRM="$T/uw.fd" WATARI_M1_USBBOOT_OK=1 WATARI_M1_USBWRITE_OK=1 run
[ "$RC" = 0 ] && echo "$OUTTXT" | grep -q -- "--usbwrite test firmware" && grep -qx "usbwrite=1" "$OUT/bundle/WATARI_M1_EFI.fd.build.txt" && ok "--usbwrite firmware with both switches: bundled, manifest carries usbwrite=1" || { bad "--usbwrite bundle"; echo "$OUTTXT" | tail -3; }
mkfd "$T/uw0.fd" 18; mkman "$T/uw0.fd" j293 0 0 1 "" "" 0 $C; echo "usbwrite=1" >> "$T/uw0.fd.build.txt"
FIRM="$T/uw0.fd" WATARI_M1_USBWRITE_OK=1 refuse "usbwrite=1 without usbboot=1" "without usbboot=1"
mkfd "$T/fbuw.fd" 19; mkman "$T/fbuw.fd" j293-e4 0 0 1 e4 "" 0 $C; echo "usbwrite=1" >> "$T/fbuw.fd.build.txt"
refuse "a --usbwrite build as a fallback" "a --usbwrite test build cannot be a fallback" --fallback-efi "e4=$T/fbuw.fd"
# a usbboot=1 manifest must say usbwrite=0|1 exactly once; conflicting duplicates of either field are refused
mkfd "$T/uwx.fd" 20
for v in 'usbboot=1\n' 'usbboot=1\nusbwrite=0\nusbwrite=0\n' 'usbboot=1\nusbwrite=yes\n' 'usbboot=1\nusbwrite=\n'; do
    mkman "$T/uwx.fd" j293 0 0 1 "" "" 0 $C; printf "$v" >> "$T/uwx.fd.build.txt"
    FIRM="$T/uwx.fd" WATARI_M1_USBBOOT_OK=1 WATARI_M1_USBWRITE_OK=1 refuse "usbboot=1 with usbwrite missing/duplicate/garbage [$v]" "exactly one usbwrite"
done
for v in 'usbboot=1\nusbwrite=0\nusbwrite=1\n' 'usbboot=0\nusbboot=1\nusbwrite=0\n'; do
    mkman "$T/uwx.fd" j293 0 0 1 "" "" 0 $C; printf "$v" >> "$T/uwx.fd.build.txt"
    FIRM="$T/uwx.fd" WATARI_M1_USBBOOT_OK=1 WATARI_M1_USBWRITE_OK=1 refuse "conflicting manifest lines [$v]" "conflicting"
done
mkfd "$T/ub0.fd" 15; mkman "$T/ub0.fd" j293 0 0 1 "" "" 0 $C; echo "usbboot=0" >> "$T/ub0.fd.build.txt"
FIRM="$T/ub0.fd" run
[ "$RC" = 0 ] && grep -qx "usbboot=0" "$OUT/bundle/WATARI_M1_EFI.fd.build.txt" && ! grep -qa "WEL2-USB-G3-TEST-BUILD" "$OUT/bundle/wel2-chain.bin" && ok "usbboot=0 firmware: bundled without any switch, manifest keeps usbboot=0, production layer" || { bad "usbboot=0 bundle"; echo "$OUTTXT" | tail -3; }

# 3e. the combined USB + keyboard firmware (usbkbd=1, docs/adr/draft-usb-keyboard-combined-run.md): its own switch only, measured
# clocks, both parts in the manifest, never a fallback; the two single switches do not bundle it, and usbboot+spikbd_win without it is refused.
kf() { mkfd "$T/$1.fd" "$2"; mkman "$T/$1.fd" j293 0 0 1 "" "" 0 $C; printf "$3" >> "$T/$1.fd.build.txt"; }
KF='usbboot=1\nusbwrite=0\nspikbd=0\nspikbd_g2=0\nspikbd_win=1\nspikbd_inputs=measured\nusbkbd=1\n'
kf uk 60 "$KF"
FIRM="$T/uk.fd" refuse "combined firmware without its switch" "set WATARI_M1_USBKBD_OK=1"
FIRM="$T/uk.fd" WATARI_M1_USBBOOT_OK=1 WATARI_M1_SPIKBD_WIN_OK=1 refuse "combined firmware with only the two single switches" "set WATARI_M1_USBKBD_OK=1"
FIRM="$T/uk.fd" WATARI_M1_USBKBD_OK=1 run
[ "$RC" = 0 ] && echo "$OUTTXT" | grep -q "NOTE: --usbboot-spikbd-win test firmware" && grep -qx "usbkbd=1" "$OUT/bundle/WATARI_M1_EFI.fd.build.txt" && grep -qa "WEL2-USB-G3-TEST-BUILD" "$OUT/bundle/wel2-chain.bin" && ok "combined firmware with WATARI_M1_USBKBD_OK=1: bundled, G3 test layer, manifest usbkbd=1" || { bad "combined bundle"; echo "$OUTTXT" | tail -3; }
kf ukp 61 'usbboot=1\nusbwrite=0\nspikbd=0\nspikbd_g2=0\nspikbd_win=1\nspikbd_inputs=placeholder\nusbkbd=1\n'
FIRM="$T/ukp.fd" WATARI_M1_USBKBD_OK=1 refuse "combined firmware with placeholder clocks" "spikbd_inputs='placeholder'"
kf ukg 68 'usbboot=1\nusbwrite=0\nspikbd=0\nspikbd_g2=0\nspikbd_win=1\nspikbd_inputs=g2-proven\nspikbd_refclk_hz=120000000\nspikbd_bus_hz=8000000\nusbkbd=1\n'
FIRM="$T/ukg.fd" WATARI_M1_USBKBD_OK=1 run
[ "$RC" = 0 ] && ok "combined firmware with g2-proven and the G2 clocks: bundled" || { bad "combined g2-proven bundle"; echo "$OUTTXT" | tail -3; }
kf ukg4 69 'usbboot=1\nusbwrite=0\nspikbd=0\nspikbd_g2=0\nspikbd_win=1\nspikbd_inputs=g2-proven\nspikbd_refclk_hz=120000000\nspikbd_bus_hz=4000000\nusbkbd=1\n'
FIRM="$T/ukg4.fd" WATARI_M1_USBKBD_OK=1 refuse "combined firmware with g2-proven and other clocks" "spikbd_inputs='g2-proven'"
for f in spikbd_refclk_hz spikbd_bus_hz; do
    kf "ukd$f" $([ $f = spikbd_refclk_hz ] && echo 70 || echo 71) "${KF}spikbd_refclk_hz=120000000\nspikbd_bus_hz=8000000\n$f=1\n"
    FIRM="$T/ukd$f.fd" WATARI_M1_USBKBD_OK=1 refuse "conflicting $f lines" "conflicting $f"
done
kf uk2 62 'usbboot=1\nusbwrite=0\nspikbd_win=1\nspikbd_inputs=measured\n'
FIRM="$T/uk2.fd" WATARI_M1_USBBOOT_OK=1 WATARI_M1_SPIKBD_WIN_OK=1 refuse "usbboot and spikbd_win without usbkbd" "without usbkbd=1"
kf uk3 63 'usbboot=0\nspikbd_win=1\nspikbd_inputs=measured\nusbkbd=1\n'
FIRM="$T/uk3.fd" WATARI_M1_USBKBD_OK=1 refuse "usbkbd without usbboot" "usbkbd=1 needs"
kf uk4 64 'usbboot=1\nusbwrite=0\nspikbd_inputs=measured\nusbkbd=1\n'
FIRM="$T/uk4.fd" WATARI_M1_USBKBD_OK=1 refuse "usbkbd without spikbd_win" "usbkbd=1 needs"
kf uk5 65 'usbboot=1\nusbwrite=1\nspikbd=0\nspikbd_g2=0\nspikbd_win=1\nspikbd_inputs=measured\nusbkbd=1\n'
FIRM="$T/uk5.fd" WATARI_M1_USBKBD_OK=1 WATARI_M1_USBWRITE_OK=1 refuse "usbkbd with usbwrite" "usbkbd=1 needs"
kf uk6 66 "${KF}usbkbd=0\n"
FIRM="$T/uk6.fd" WATARI_M1_USBKBD_OK=1 refuse "conflicting usbkbd lines" "conflicting"
mkfd "$T/fbuk.fd" 67; mkman "$T/fbuk.fd" j293-e4 0 0 1 e4 "" 0 $C; echo "usbkbd=1" >> "$T/fbuk.fd.build.txt"
refuse "a combined build as a fallback" "test build cannot be a fallback" --fallback-efi "e4=$T/fbuk.fd"

# 4. the accepting run: both fallbacks declared; a full bundle
run --fallback-efi "e4=$T/e4.fd" --fallback-efi "e1=$T/e1.fd"
B="$OUT/bundle"
if [ "$RC" = 0 ]; then ok "accepted: e4 and e1 declared (bundle built)"; else bad "accepted run failed (rc=$RC)"; echo "$OUTTXT" | tail -5; fi
for n in WATARI_M1_EFI.fd WATARI_M1_EFI-e4.fd WATARI_M1_EFI-e1.fd; do
    [ -f "$B/$n" ] && [ -f "$B/$n.build.txt" ] && grep -q "  $n\$" "$B/SHA256SUMS" && ok "bundle has $n, its manifest, and a SHA256SUMS line" || bad "bundle lacks $n / manifest / SHA256SUMS line"
done
cmp -s "$B/WATARI_M1_EFI.fd" "$T/main.fd" && ok "main WATARI_M1_EFI.fd is the plain j293 file" || bad "main firmware changed"
cmp -s "$B/WATARI_M1_EFI-e4.fd" "$T/e4.fd" && cmp -s "$B/WATARI_M1_EFI-e1.fd" "$T/e1.fd" && ok "fallback copies are byte-identical" || bad "fallback copies differ"
( cd "$B" && shasum -a 256 -c SHA256SUMS >/dev/null 2>&1 ) && ok "shasum -c SHA256SUMS passes" || bad "shasum -c SHA256SUMS fails"
echo "$OUTTXT" | grep -q "guard: fallback e4" && echo "$OUTTXT" | grep -q "guard: fallback e1" && ok "the build log names both fallback guards" || bad "no fallback guard lines in the log"

# 5. no fallback declared: the bundle has none (the day-3 bundle is unchanged)
run
[ "$RC" = 0 ] && [ ! -e "$OUT/bundle/WATARI_M1_EFI-e4.fd" ] && [ ! -e "$OUT/bundle/WATARI_M1_EFI-e1.fd" ] && ok "no --fallback-efi: no fallback in the bundle" || bad "bundle without declarations has fallbacks or failed"

echo "$PASS passed, $FAIL failed"
[ "$FAIL" = 0 ]
