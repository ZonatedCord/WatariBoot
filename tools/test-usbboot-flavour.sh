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
WatariM1Pkg/Library/WatariDiskClassifyLib'
want() {   # $1 label, $2 expected rc, $3 list text, $4 flag
    printf '%s\n' "$3" > "$T/l.txt"; "$CHK" "$T/l.txt" "$4" >/dev/null 2>"$T/err"; local rc=$?
    [ "$rc" = "$2" ] && ok "$1" || { bad "$1 (rc=$rc, wanted $2)"; cat "$T/err"; }
}
want "production list, usbboot=0: accepted" 0 "$BASE" 0
want "usbboot list with the three modules, usbboot=1: accepted" 0 "$BASE
$USB3" 1
want "NEGATIVE: production (usbboot=0) carrying the three modules: refused" 1 "$BASE
$USB3" 0
want "NEGATIVE: production carrying only the guard: refused" 1 "$BASE
WatariM1Pkg/Drivers/WatariUsbDiskGuardDxe" 0
want "NEGATIVE: usbboot=1 without the guard modules: refused" 1 "$BASE" 1
want "NEGATIVE: usbboot=1 missing the classifier: refused" 1 "$BASE
WatariM1Pkg/Drivers/WatariUsbDiskGuardDxe
WatariM1Pkg/Drivers/WatariUsbMassStorageDxe" 1
want "NEGATIVE: stock UsbMassStorageDxe in a usbboot build: refused" 1 "$BASE
$USB3
MdeModulePkg/Bus/Usb/UsbMassStorageDxe" 1
want "NEGATIVE: stock UsbMassStorageDxe in production: refused" 1 "$BASE
MdeModulePkg/Bus/Usb/UsbMassStorageDxe" 0
"$CHK" >/dev/null 2>&1; [ "$?" = 2 ] && ok "no arguments: usage, exit 2" || bad "no arguments"

# build script: exclusivity is checked before anything else happens
B="$HERE/build-edk2-m1.sh"
for other in --usbprobe --usbhost --usbg3 --spikbd --bench --ramdisk; do
    out="$("$B" --usbboot "$other" 2>&1)"; rc=$?
    [ "$rc" = 2 ] && echo "$out" | grep -q "usbboot cannot be combined" && ok "--usbboot with $other: refused (exit 2)" || { bad "--usbboot with $other (rc=$rc)"; echo "$out" | tail -2; }
done
grep -q '^    echo "usbboot=\$USBBOOT"$' "$B" && grep -q '^USBBOOT=0$' "$B" && grep -q -- '--usbboot) USBBOOT=1' "$B" && ok "build script: default USBBOOT=0, manifest always writes usbboot=\$USBBOOT" || bad "build script: manifest field"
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
        for m in ("WatariUsbDiskGuardDxe", "WatariUsbMassStorageDxe", "WatariDiskClassifyLib"):
            if m in t:
                assert any("WATARI_M1_USBBOOT" in x for x in stack), (p, t)
                seen.add(m)
    if p.endswith(".dsc"): assert len(seen) == 3, seen
    else: assert seen == {"WatariUsbDiskGuardDxe", "WatariUsbMassStorageDxe"}, seen
PY
echo "$PASS passed, $FAIL failed"
[ "$FAIL" = 0 ]
