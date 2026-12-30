#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test of the combined --usbboot-spikbd-win flavour (docs/adr/draft-usb-keyboard-combined-run.md): no EDK2 build, no device.
#   tools/test-usbkbd-flavour.sh
# 1. the build script takes the new flag alone, needs all four inputs, and the old refusals stand;
# 2. the two module-list checks accept the union and still refuse a half of it;
# 3. the two SSDTs that are now installed together do not collide with each other or with the DSDT.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"; REPO="$(cd "$HERE/.." && pwd)"
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
PASS=0; FAIL=0
ok()  { PASS=$((PASS + 1)); echo "ok   $1"; }
bad() { FAIL=$((FAIL + 1)); echo "FAIL $1"; }
B="$HERE/build-edk2-m1.sh"
IN="WATARI_M1_SPIKBD_REFCLK_HZ=120000000 WATARI_M1_SPIKBD_BUS_HZ=8000000 WATARI_M1_USB_CID=PNP0D10 WATARI_M1_USB_CCA=1"
want() {   # $1 label, $2 expected text of an exit-2 refusal, then env assignments, "--", script flags
    local label="$1" text="$2"; shift 2
    local envs=(); while [ "$1" != -- ]; do envs+=("$1"); shift; done; shift
    env -u WATARI_M1_SPIKBD_REFCLK_HZ -u WATARI_M1_SPIKBD_BUS_HZ -u WATARI_M1_USB_CID -u WATARI_M1_USB_CCA ${envs[@]+"${envs[@]}"} "$B" "$@" >/dev/null 2>"$T/err"; local rc=$?
    { [ "$rc" = 2 ] && grep -q -- "$text" "$T/err"; } && ok "$label" || { bad "$label (rc=$rc)"; tail -2 "$T/err"; }
}
for other in --usbprobe --usbhost --usbg3 --usbg3-ladder --usbboot "--usbboot --usbwrite" --usbwrite --spikbd --spikbd-g2 --spikbd-words --spikbd-win --bench --ramdisk; do
    # shellcheck disable=SC2086
    want "combined with $other: refused" "cannot be combined" $IN -- --usbboot-spikbd-win $other
done
# shellcheck disable=SC2086
want "old refusal stands: --usbboot --spikbd-win" "cannot be combined" $IN -- --usbboot --spikbd-win
want "no inputs: refused" "no default" -- --usbboot-spikbd-win
want "USB inputs only: refused" "WATARI_M1_SPIKBD_" WATARI_M1_USB_CID=PNP0D10 WATARI_M1_USB_CCA=1 -- --usbboot-spikbd-win
want "keyboard inputs only: refused" "WATARI_M1_USB_CID" WATARI_M1_SPIKBD_REFCLK_HZ=120000000 WATARI_M1_SPIKBD_BUS_HZ=8000000 -- --usbboot-spikbd-win
line() { grep -qF -- "$1" "$B" && ok "$2" || bad "$2"; }
line 'echo "usbkbd=$USBKBD"' "the manifest always writes usbkbd="
line '[ "$USBKBD" = 1 ] && SUFFIX="${SUFFIX/-usbboot/-usbkbd}" && SUFFIX="${SUFFIX/-spikbd-win/}"' "its own output suffix"
line 'echo "usb_hubs=$USBHUBS"' "the manifest always writes usb_hubs="
grep -q '^USBHUBS=0$' "$B" && ok "hubs are off by default" || bad "hubs default"
# shellcheck disable=SC2086
want "--usb-hubs alone: refused" "needs --usbboot" -- --usb-hubs
want "--usb-hubs with --spikbd-win: refused" "needs --usbboot" $IN -- --spikbd-win --usb-hubs

D=MdeModulePkg/Core/Dxe/DxeMain
L="$D
WatariM1Pkg/Drivers/WatariUsbDiskGuardDxe
WatariM1Pkg/Drivers/WatariUsbMassStorageDxe
WatariM1Pkg/Library/WatariDiskClassifyLib
WatariM1Pkg/Drivers/WatariUsbSsdtDxe
WatariM1Pkg/Drivers/WatariDartDxe
WatariM1Pkg/Library/WatariUsbDmaBringupLib
MdeModulePkg/Bus/Pci/NonDiscoverablePciDeviceDxe
MdeModulePkg/Bus/Pci/XhciDxe
MdeModulePkg/Bus/Usb/UsbBusDxe
WatariM1Pkg/Drivers/WatariSpiKbdSsdtDxe
WatariM1Pkg/Library/WatariSpiKbdPlatformLib"
printf '%s\n' "$L" > "$T/both"
printf '%s\n' "$L" WatariM1Pkg/Drivers/WatariSpiKbdProbeDxe > "$T/probe"
"$HERE/check-m1-usbboot.sh" "$T/both" 1 0 0 >/dev/null 2>&1 && "$HERE/check-m1-spikbd.sh" "$T/both" 0 1 >/dev/null 2>&1 && ok "modules: the union passes both checks" || bad "modules: the union"
"$HERE/check-m1-spikbd.sh" "$T/probe" 0 1 >/dev/null 2>&1 && bad "modules: the probe driver passed" || ok "modules: the keyboard probe driver is refused"

# the two SSDTs (template form; each driver's own tests tie its bytes to its template) and the DSDT
python3 -I - "$REPO/edk2-apple/WatariM1Pkg/AcpiTables" <<'PY' && ok "ACPI: OEM table IDs, device names and _HID/_UID pairs do not collide" || bad "ACPI collision"
import re, sys
d = sys.argv[1]
def read(n):
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", open(d + "/" + n).read(), flags=re.S)
usb = read("WatariUsbSsdt.asl.template"); kbd = read("WatariSpiKbdSsdt.asl.template"); dsdt = read("Dsdt.asl")
tables, devices, ids = [], [], []
for text, ctls in ((dsdt, [None]), (usb, ["0", "1"]), (kbd, [None])):
    for c in ctls:
        t = text if c is None else text.replace("@@CTL@@", c)
        tables += re.findall(r'DefinitionBlock\s*\(\s*"[^"]*",\s*"(?:DSDT|SSDT)",\s*\d+,\s*"[^"]*",\s*"([^"]*)"', t)
        if c != "1":
            pass
        for body in re.split(r"(?=Device\s*\()", t)[1:]:
            name = re.match(r"Device\s*\(\s*(\w+)", body).group(1)
            hid = re.search(r'_HID,\s*(?:"(\w+)"|(@@CID_Q3@@))', body); uid = re.search(r"_UID,\s*([\w@]+)", body)
            if name != "RHUB":
                devices.append(name)
                if hid and uid:
                    ids.append((hid.group(1) or hid.group(2), uid.group(1).replace('@@CTL@@', c or '')))
assert len(tables) == 4 and len(set(tables)) == 4, tables
assert len(set(devices)) == len(devices), devices
assert len(set(ids)) == len(ids), ids
assert {"XHC0", "XHC1", "SKBD"} <= set(devices), devices
PY
echo "$PASS passed, $FAIL failed"
[ "$FAIL" = 0 ]
