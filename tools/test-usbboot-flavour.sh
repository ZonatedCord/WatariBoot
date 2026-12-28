#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# watari-usb G5 U-33: host test of the --usbboot build flavour (no EDK2 build, no download, no device).
#   tools/test-usbboot-flavour.sh
# 1. module-list check (tools/check-m1-usbboot.sh): production + usbboot modules refused, usbboot without them refused, stock UsbMassStorageDxe refused everywhere;
# 2. tools/build-edk2-m1.sh: --usbboot is exclusive with the other test flags (refused with exit 2 before any work), the manifest writes usbboot=$USBBOOT
#    (so every flavour writes the field), the DSC/FDF add the three modules only under WATARI_M1_USBBOOT, the stock module is in neither file.
# The payload side (usbboot=1 needs WATARI_M1_USBBOOT_OK, never a fallback, manifest copied) is in tools/m3a/test_fallback_guard.sh.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"; REPO="$(cd "$HERE/.." && pwd)"
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
PASS=0; FAIL=0
ok()  { PASS=$((PASS + 1)); echo "ok   $1"; }
bad() { FAIL=$((FAIL + 1)); echo "FAIL $1"; }
CHK="$HERE/check-m1-usbboot.sh"
BASE='MdePkg/Library/BaseLib
WatariM1Pkg/Drivers/WatariSimpleFbDxe
MdeModulePkg/Universal/SmbiosDxe'
USB3='WatariM1Pkg/Drivers/WatariUsbDiskGuardDxe
WatariM1Pkg/Drivers/WatariUsbMassStorageDxe
WatariM1Pkg/Library/WatariDiskClassifyLib
WatariM1Pkg/Drivers/WatariUsbSsdtDxe
WatariM1Pkg/Drivers/WatariDartDxe
WatariM1Pkg/Library/WatariUsbDmaBringupLib'
STACK='MdeModulePkg/Bus/Pci/NonDiscoverablePciDeviceDxe
MdeModulePkg/Bus/Pci/XhciDxe
MdeModulePkg/Bus/Usb/UsbBusDxe'
RORD='WatariM1Pkg/Drivers/WatariUsbRoReadDxe'
DART='WatariM1Pkg/Drivers/WatariDartDxe'
DMALIB='WatariM1Pkg/Library/WatariUsbDmaBringupLib'
USB3NODART='WatariM1Pkg/Drivers/WatariUsbDiskGuardDxe
WatariM1Pkg/Drivers/WatariUsbMassStorageDxe
WatariM1Pkg/Library/WatariDiskClassifyLib
WatariM1Pkg/Drivers/WatariUsbSsdtDxe'
want() {   # $1 label, $2 expected rc, $3 list text, $4 flag, $5 optional usbg3 flag
    printf '%s\n' "$3" > "$T/l.txt"; "$CHK" "$T/l.txt" "$4" ${5:+"$5"} ${6:+"$6"} >/dev/null 2>"$T/err"; local rc=$?
    [ "$rc" = "$2" ] && ok "$1" || { bad "$1 (rc=$rc, wanted $2)"; cat "$T/err"; }
}
want "production list, usbboot=0: accepted" 0 "$BASE" 0
want "usbboot list with guard + modules + USB stack, usbboot=1: accepted" 0 "$BASE
$USB3
$STACK" 1
want "NEGATIVE (U-33b): usbboot=1 without the USB stack: refused" 1 "$BASE
$USB3" 1
want "NEGATIVE (U-33b): usbboot=1 missing XhciDxe only: refused" 1 "$BASE
$USB3
MdeModulePkg/Bus/Pci/NonDiscoverablePciDeviceDxe
MdeModulePkg/Bus/Usb/UsbBusDxe" 1
want "NEGATIVE (U-33b): usbboot=1 carrying the G3-only WatariUsbRoReadDxe: refused" 1 "$BASE
$USB3
$STACK
$RORD" 1
want "NEGATIVE (U-33b): production carrying the USB stack: refused" 1 "$BASE
$STACK" 0
want "usbg3 list (stack + read driver + bring-up lib, no guard), usbboot=0 usbg3=1: accepted" 0 "$BASE
$STACK
$RORD
$DMALIB" 0 1
want "NEGATIVE (G5-FR-7): usbg3 list without the bring-up library: refused" 1 "$BASE
$STACK
$RORD" 0 1
want "NEGATIVE (G5-FR-7): usbg3 carrying WatariDartDxe: refused" 1 "$BASE
$STACK
$RORD
$DMALIB
$DART" 0 1
want "NEGATIVE (G5-FR-7): usbboot=1 without WatariDartDxe: refused" 1 "$BASE
$USB3NODART
$STACK
$DMALIB" 1
want "NEGATIVE (G5-FR-7): usbboot=1 without the bring-up library: refused" 1 "$BASE
$USB3NODART
$DART
$STACK" 1
want "NEGATIVE (G5-FR-7): production carrying WatariDartDxe: refused" 1 "$BASE
$DART" 0
want "NEGATIVE (G5-FR-7): production carrying the bring-up library: refused" 1 "$BASE
$DMALIB" 0
want "NEGATIVE (U-33b): production carrying WatariUsbRoReadDxe: refused" 1 "$BASE
$RORD" 0
want "NEGATIVE: production (usbboot=0) carrying the three modules: refused" 1 "$BASE
$USB3" 0
want "NEGATIVE: production carrying only the guard: refused" 1 "$BASE
WatariM1Pkg/Drivers/WatariUsbDiskGuardDxe" 0
want "NEGATIVE: usbboot=1 without the guard modules: refused" 1 "$BASE" 1
want "NEGATIVE: usbboot=1 missing the classifier: refused" 1 "$BASE
WatariM1Pkg/Drivers/WatariUsbDiskGuardDxe
WatariM1Pkg/Drivers/WatariUsbMassStorageDxe
WatariM1Pkg/Drivers/WatariUsbSsdtDxe" 1
want "NEGATIVE (U-40): usbboot=1 without the SSDT driver: refused" 1 "$BASE
WatariM1Pkg/Drivers/WatariUsbDiskGuardDxe
WatariM1Pkg/Drivers/WatariUsbMassStorageDxe
WatariM1Pkg/Library/WatariDiskClassifyLib" 1
want "NEGATIVE (U-40): production carrying only the SSDT driver: refused" 1 "$BASE
WatariM1Pkg/Drivers/WatariUsbSsdtDxe" 0
want "NEGATIVE: stock UsbMassStorageDxe in a usbboot build: refused" 1 "$BASE
$USB3
$STACK
MdeModulePkg/Bus/Usb/UsbMassStorageDxe" 1
want "NEGATIVE: stock UsbMassStorageDxe in production: refused" 1 "$BASE
MdeModulePkg/Bus/Usb/UsbMassStorageDxe" 0
WT='WatariM1Pkg/Drivers/WatariUsbWriteTest'
FULL="$BASE
$USB3
$STACK"
want "U-38: --usbboot --usbwrite list with the write test: accepted" 0 "$FULL
$WT" 1 0 1
want "NEGATIVE (U-38): plain --usbboot carrying the write test: refused" 1 "$FULL
$WT" 1
want "NEGATIVE (U-38): production carrying the write test: refused" 1 "$BASE
$WT" 0
want "NEGATIVE (U-38): usbg3 carrying the write test: refused" 1 "$BASE
$STACK
$RORD
$DMALIB
$WT" 0 1
want "NEGATIVE (U-38): --usbwrite build without the write test: refused" 1 "$FULL" 1 0 1
want "NEGATIVE (U-38): --usbwrite without --usbboot: refused" 1 "$BASE
$WT" 0 0 1
out="$("$HERE/build-edk2-m1.sh" --usbwrite 2>&1)"; rc=$?
[ "$rc" = 2 ] && echo "$out" | grep -q "needs --usbboot" && ok "NEGATIVE (U-38): --usbwrite without --usbboot: build refused (exit 2)" || bad "--usbwrite alone (rc=$rc)"
for v in "WATARI_M1_USBWRITE_MIB=0" "WATARI_M1_USBWRITE_MIB=2048"; do
    out="$(env "$v" WATARI_M1_USB_CID=PNP0D10 WATARI_M1_USB_CCA=0 "$HERE/build-edk2-m1.sh" --usbboot --usbwrite 2>&1)"; rc=$?
    [ "$rc" = 2 ] && echo "$out" | grep -q "WATARI_M1_USBWRITE" && ok "NEGATIVE (U-38): $v refused" || bad "$v (rc=$rc)"
done
grep -q '^    echo "usbwrite=\$USBWRITE"$' "$HERE/build-edk2-m1.sh" && grep -q '^USBWRITE=0$' "$HERE/build-edk2-m1.sh" && ok "build script: default USBWRITE=0, manifest always writes usbwrite=" || bad "manifest usbwrite"
python3 -I - "$REPO/edk2-apple/WatariM1Pkg/WatariM1Pkg.dsc" "$REPO/edk2-apple/WatariM1Pkg/WatariM1Pkg.fdf" <<'PY' && ok "U-38: dsc/fdf list the write test only under !if WATARI_M1_USBWRITE == TRUE (inside the USBBOOT block)" || bad "write test placement"
import sys
for p in sys.argv[1:]:
    stack, seen = [], 0
    for ln in open(p):
        t = ln.strip()
        if t.startswith("!if"): stack.append(t.replace(" ", ""))
        elif t.startswith("!endif"): stack.pop()
        if t.startswith("#"): continue
        if "WatariUsbWriteTest.inf" in t:
            assert "!if$(WATARI_M1_USBWRITE)==TRUE" in stack and "!if$(WATARI_M1_USBBOOT)==TRUE" in stack, (p, stack)
            seen += 1
    assert seen == 1, (p, seen)
PY
"$CHK" >/dev/null 2>&1; [ "$?" = 2 ] && ok "no arguments: usage, exit 2" || bad "no arguments"

# build script: exclusivity is checked before anything else happens
B="$HERE/build-edk2-m1.sh"
# U-40: _CID/_CCA are required build inputs, never defaulted: refused with exit 2 before any work
for v in "" "WATARI_M1_USB_CID=PNP0D10" "WATARI_M1_USB_CCA=1" "WATARI_M1_USB_CID=PNP0D11 WATARI_M1_USB_CCA=1" "WATARI_M1_USB_CID=PNP0D10 WATARI_M1_USB_CCA=2"; do
    out="$(env -u WATARI_M1_USB_CID -u WATARI_M1_USB_CCA $v "$HERE/build-edk2-m1.sh" --usbboot 2>&1)"; rc=$?
    [ "$rc" = 2 ] && echo "$out" | grep -q "no default" && ok "NEGATIVE: --usbboot with inputs [$v]: refused (exit 2, no default)" || { bad "--usbboot with inputs [$v] (rc=$rc)"; echo "$out" | tail -2; }
done
for other in --usbprobe --usbhost --usbg3 --spikbd --bench --ramdisk; do
    out="$("$B" --usbboot "$other" 2>&1)"; rc=$?
    [ "$rc" = 2 ] && echo "$out" | grep -q "usbboot cannot be combined" && ok "--usbboot with $other: refused (exit 2)" || { bad "--usbboot with $other (rc=$rc)"; echo "$out" | tail -2; }
done
grep -q '^    echo "usbboot=\$USBBOOT"$' "$B" && grep -q '^USBBOOT=0$' "$B" && grep -q -- '--usbboot) USBBOOT=1' "$B" && ok "build script: default USBBOOT=0, manifest always writes usbboot=\$USBBOOT" || bad "build script: manifest field"
# issue 125: the DWC3 init order of the --usbboot bring-up is an explicit build setting, U-Boot unless asked otherwise, recorded in the manifest
out="$(env WATARI_M1_USB_ORDER=linux WATARI_M1_USB_CID=PNP0D10 WATARI_M1_USB_CCA=0 "$B" --usbboot 2>&1)"; rc=$?
[ "$rc" = 2 ] && echo "$out" | grep -q "WATARI_M1_USB_ORDER" && ok "NEGATIVE (issue 125): unknown USB init order: refused (exit 2)" || { bad "USB order linux (rc=$rc)"; echo "$out" | tail -2; }
grep -q '^USB_ORDER="\${WATARI_M1_USB_ORDER:-uboot}"$' "$B" && ok "build script: the --usbboot order defaults to uboot" || bad "build script: order default"
grep -q '^    echo "usb_order=\$(\[ "\$USBBOOT" = 1 \] && echo "\$USB_ORDER")"$' "$B" && ok "build script: manifest records usb_order (empty without --usbboot)" || bad "build script: usb_order field"
grep -q 'WatariDmaBringUp ("g5", &Node, G5_PROFILE, ' "$REPO/edk2-apple/WatariM1Pkg/Drivers/WatariDartDxe/WatariDartDxe.c" &&
    grep -q 'WatariDmaBringUp ("g3", &Node, WUH_PROFILE_DEFAULT, ' "$REPO/edk2-apple/WatariM1Pkg/Drivers/WatariUsbRoReadDxe/WatariUsbRoReadDxe.c" &&
    ok "g5 bring-up takes the build's order, the g3 read driver keeps the default one" || bad "bring-up profile arguments"
grep -q 'for k in .*usb_order' "$HERE/m3a/build-m1-payload.sh" && ok "bundle script refuses conflicting usb_order= lines" || bad "bundle script: usb_order"
grep -q 'check-m1-usbboot.sh" "\$WORKSPACE/built-modules.txt" "\$USBBOOT"' "$B" && ok "build script runs the module-list check with the flag" || bad "build script lacks the check call"
D="$REPO/edk2-apple/WatariM1Pkg/WatariM1Pkg"
# the three modules appear in the dsc/fdf only inside a USBBOOT conditional
python3 -I - "$D.dsc" "$D.fdf" <<'PY' && ok "dsc/fdf: guard, mass storage and classifier only under !if WATARI_M1_USBBOOT == TRUE; stock UsbMassStorageDxe in neither" || bad "dsc/fdf conditionals"
import re, sys
for p in sys.argv[1:]:
    stack, seen = [], set()
    for ln in open(p):
        t = ln.strip()
        if t.startswith("!if"): stack.append(t)
        elif t.startswith("!endif"): stack.pop()
        if t.startswith("#"): continue
        assert "UsbMassStorageDxe" not in t.replace("WatariUsbMassStorageDxe", ""), (p, t)
        for m in ("WatariUsbDiskGuardDxe", "WatariUsbMassStorageDxe", "WatariDiskClassifyLib", "WatariUsbSsdtDxe"):
            if m in t:
                assert any("WATARI_M1_USBBOOT" in x for x in stack), (p, t)
                seen.add(m)
    if p.endswith(".dsc"): assert len(seen) == 4, seen
    else: assert seen == {"WatariUsbDiskGuardDxe", "WatariUsbMassStorageDxe", "WatariUsbSsdtDxe"}, seen
PY
# U-33b: the EDK2 USB stack sits in the dsc/fdf only under a USB (usbg3) or USBBOOT conditional and is listed for USBBOOT too; the G3-only read driver
# only under WATARI_M1_USB, never under USBBOOT
python3 -I - "$D.dsc" "$D.fdf" <<'PY' && ok "dsc/fdf: USB stack under USB||USBBOOT, WatariUsbRoReadDxe only under WATARI_M1_USB" || bad "dsc/fdf USB stack conditionals"
import sys
for p in sys.argv[1:]:
    stack, seen = [], set()
    for ln in open(p):
        t = ln.strip()
        if t.startswith("!if"): stack.append(t)
        elif t.startswith("!endif"): stack.pop()
        if t.startswith("#"): continue
        for m in ("NonDiscoverablePciDeviceDxe", "XhciDxe", "UsbBusDxe"):
            if m + ".inf" in t:
                assert stack and "WATARI_M1_USB)" in stack[-1] and "WATARI_M1_USBBOOT" in stack[-1], (p, t, stack)
                seen.add(m)
        if "WatariUsbRoReadDxe.inf" in t:
            # under WATARI_M1_USB, possibly inside the ladder's own !if / !else
            assert any("WATARI_M1_USB)" in x for x in stack) and not any("USBBOOT" in x for x in stack), (p, t, stack)
            seen.add("ro")
    assert seen == {"NonDiscoverablePciDeviceDxe", "XhciDxe", "UsbBusDxe", "ro"}, (p, seen)
PY
# G5-FR-7: WatariDartDxe sits in dsc/fdf only under WATARI_M1_USBBOOT (never under WATARI_M1_USB alone); WatariUsbDmaBringupLib is mapped in the dsc,
# and is listed as a library by exactly two modules: WatariUsbRoReadDxe (G3) and WatariDartDxe (usbboot)
python3 -I - "$D.dsc" "$D.fdf" "$REPO/edk2-apple/WatariM1Pkg" <<'PY' && ok "dsc/fdf: WatariDartDxe only under WATARI_M1_USBBOOT; bring-up library linked by WatariUsbRoReadDxe + WatariDartDxe only" || bad "WatariDartDxe placement"
import sys, pathlib
for p in sys.argv[1:3]:
    stack, seen = [], 0
    for ln in open(p):
        t = ln.strip()
        if t.startswith("!if"): stack.append(t)
        elif t.startswith("!endif"): stack.pop()
        if t.startswith("#"): continue
        if "WatariDartDxe.inf" in t:
            assert stack and stack[-1].replace(" ", "") == "!if$(WATARI_M1_USBBOOT)==TRUE", (p, t, stack)
            seen += 1
    assert seen == 1, (p, seen)
users = sorted(i.parent.name for i in pathlib.Path(sys.argv[3]).rglob("*.inf") if any(l.strip() == "WatariUsbDmaBringupLib" for l in i.read_text().splitlines()))
assert users == ["WatariDartDxe", "WatariUsbRoReadDxe"], users
PY
# U-40: the dsc stops (!error) without CID/CCA, the SSDT driver has no #ifndef-default, the fill tool has no defaults
grep -q '!error "WATARI_M1_USB_CID is required' "$D.dsc" && grep -q '!error "WATARI_M1_USB_CCA is required' "$D.dsc" && ok "dsc: !error without WATARI_M1_USB_CID / WATARI_M1_USB_CCA" || bad "dsc !error lines"
S="$REPO/edk2-apple/WatariM1Pkg/Drivers/WatariUsbSsdtDxe/WatariUsbSsdtDxe.c"
grep -q '^#error "WATARI_USB_CID' "$S" && grep -q '^#error "WATARI_USB_CCA' "$S" && ok "ssdt driver: #error without the build inputs" || bad "ssdt driver #error"
python3 -I "$HERE/fill-usb-ssdt.py" >/dev/null 2>&1; [ "$?" = 2 ] && ok "NEGATIVE: fill-usb-ssdt.py without --cid/--cca: usage error" || bad "fill tool without inputs"
python3 -I "$HERE/fill-usb-ssdt.py" --cid PNP0D10 --cca 1 -o "$T/f.asl" && python3 -I "$HERE/check-dsdt-usb.py" "$T/f.asl" --filled --base 0x382280000 --len 0x8000 --gsiv 809 --uid 0 >/dev/null && ok "filled template passes check-dsdt-usb.py --filled" || bad "check-dsdt-usb --filled"
# U-40b: the manifest says whether CID/CCA are decided; the usbboot test path needs iasl (compare_aml.py fails without it)
grep -q 'usb_inputs=\$(\[ "\$USBBOOT" = 1 \]' "$B" && grep -q 'WATARI_M1_USB_INPUTS_DECIDED:-}" = 1 \] && echo decided || echo placeholder' "$B" && ok "build script: manifest usb_inputs=decided only with WATARI_M1_USB_INPUTS_DECIDED=1, else placeholder" || bad "manifest usb_inputs"
if command -v iasl >/dev/null; then PATH_NOIASL="/usr/bin:/bin"; else PATH_NOIASL="$PATH"; fi
mkdir -p "$T/aml"; PATH="$PATH_NOIASL" python3 -I "$REPO/edk2-apple/WatariM1Pkg/Drivers/WatariUsbSsdtDxe/tests/compare_aml.py" "$T/aml" "$T/ref" >/dev/null 2>&1; [ "$?" = 1 ] && ok "NEGATIVE: compare_aml.py without iasl fails (not skipped)" || bad "compare_aml.py without iasl"
echo "$PASS passed, $FAIL failed"
[ "$FAIL" = 0 ]
