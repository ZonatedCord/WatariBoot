#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Disinstallazione completa di Watari Boot dal Mac.
#  - disinstalla SOLO i pacchetti brew che non erano in brew-prima.txt;
#  - chiede conferma prima di cancellare la cartella dati sul disco esterno;
#  - cancella ~/WatariBoot-specs (specifiche Arm, task M0-A) con --yes.
# Default: DRY-RUN (stampa soltanto). Esegue davvero solo con --yes.
set -euo pipefail

WATARI_DATA="${WATARI_DATA:-/Volumes/Arthur Fonzarelli/WatariBoot-data}"
BEFORE="$WATARI_DATA/brew-prima.txt"
# Specifiche Arm scaricate per il task M0-A (PDF + testo estratto), sul disco interno.
SPECS="${WATARI_SPECS:-$HOME/WatariBoot-specs}"
DO=0
[ "${1:-}" = "--yes" ] && DO=1

# Le specifiche stanno nella home: si gestiscono prima del controllo del disco esterno.
if [ -d "$SPECS" ]; then
    echo "Specifiche Arm (M0-A): $SPECS ($(du -sh "$SPECS" 2>/dev/null | cut -f1))"
    if [ "$DO" = 1 ]; then
        rm -rf "$SPECS"
        echo "Cartella specifiche cancellata: $SPECS"
    else
        echo "  (dry-run) rm -rf \"$SPECS\""
    fi
else
    echo "Specifiche Arm (M0-A): $SPECS non presente."
fi

# QEMU 11.1.2 source build (#42, tools/qemu-watari): the work image is mounted at /private/tmp/watari-qemu.
# The tarball and the image file live in $WATARI_DATA/qemu-watari/ and go with the data folder below.
# ninja (brew, build prerequisite) is not in brew-prima.txt, so the diff below uninstalls it with the rest.
QW=/private/tmp/watari-qemu
if [[ "$(mount)" == *" on $QW "* ]]; then
    echo "QEMU work image mounted at $QW ($(du -sh "$QW" 2>/dev/null | cut -f1))"
    if [ "$DO" = 1 ]; then
        hdiutil detach "$QW" && echo "QEMU work image detached."
    else
        echo "  (dry-run) hdiutil detach $QW"
    fi
else
    echo "QEMU work image: not mounted."
fi
# Second work image (G2-5a): mounted at /private/tmp/watari-qemu-g2, the image file is in $WATARI_DATA/qemu-watari/.
QW2=/private/tmp/watari-qemu-g2
if [[ "$(mount)" == *" on $QW2 "* ]]; then
    echo "QEMU G2 work image mounted at $QW2 ($(du -sh "$QW2" 2>/dev/null | cut -f1))"
    if [ "$DO" = 1 ]; then
        hdiutil detach "$QW2" && echo "QEMU G2 work image detached."
    else
        echo "  (dry-run) hdiutil detach $QW2"
    fi
else
    echo "QEMU G2 work image: not mounted."
fi
# Third work image (N-5, 2026-12-16, series 0001-0012): mounted at /private/tmp/watari-qemu-n5. The image file moved on 2026-12-16 to $WATARI_DATA/qemu-watari/work-n5.sparseimage; the copy it was made from, /private/tmp/work-n5.sparseimage (internal disk), may still be there: both are listed.
QW3=/private/tmp/watari-qemu-n5
if [[ "$(mount)" == *" on $QW3 "* ]]; then
    echo "QEMU N-5 work image mounted at $QW3 ($(du -sh "$QW3" 2>/dev/null | cut -f1))"
    if [ "$DO" = 1 ]; then
        hdiutil detach "$QW3" && echo "QEMU N-5 work image detached."
    else
        echo "  (dry-run) hdiutil detach $QW3"
    fi
else
    echo "QEMU N-5 work image: not mounted."
fi
for N5IMG in "$WATARI_DATA/qemu-watari/work-n5.sparseimage" /private/tmp/work-n5.sparseimage; do
    if [ -f "$N5IMG" ]; then
        if [ "$N5IMG" = "$WATARI_DATA/qemu-watari/work-n5.sparseimage" ]; then
            # on the data disk: it goes with the data folder below; the explicit line is only for the record
            echo "N-5 image file on the data disk: $N5IMG (removed together with the data folder below)"
        elif [ "$DO" = 1 ] && [[ "$(mount)" != *" on $QW3 "* ]]; then
            rm -f "$N5IMG" && echo "N-5 image file removed: $N5IMG"
        else
            echo "  (dry-run or still mounted) rm $N5IMG"
        fi
    fi
done
# Fourth work image (G3 ladder, series 0001-0013): mounted at /private/tmp/watari-qemu-ladder, the image file is in $WATARI_DATA/qemu-watari/.
QW4=/private/tmp/watari-qemu-ladder
if [[ "$(mount)" == *" on $QW4 "* ]]; then
    echo "QEMU ladder work image mounted at $QW4 ($(du -sh "$QW4" 2>/dev/null | cut -f1))"
    if [ "$DO" = 1 ]; then
        hdiutil detach "$QW4" && echo "QEMU ladder work image detached."
    else
        echo "  (dry-run) hdiutil detach $QW4"
    fi
else
    echo "QEMU ladder work image: not mounted."
fi
# N-6 Windows driver build VM (docs/design/watari-spi-kbd/BUILD-ENV.md): EWDK ISO, source ISOs, the VM overlay
# with its own efi/vars copies (the in-guest test certificate lives only inside the overlay). The base
# win11.qcow2 is NOT touched here (it is the bench disk). All of it is also inside the data folder removed below.
N6_FILES=("$WATARI_DATA/ewdk/EWDK_26H2_28000.iso" "$WATARI_DATA/ewdk/watari-src.iso"
          "$WATARI_DATA/vm/build-vm.qcow2" "$WATARI_DATA/vm/build-vm-efi.img" "$WATARI_DATA/vm/build-vm-vars.img")
if [ -f "$WATARI_DATA/run/build-vm.pid" ] && kill -0 "$(cat "$WATARI_DATA/run/build-vm.pid")" 2>/dev/null; then
    echo "N-6 build VM is RUNNING: stop it first (tools/spi-kbd/build-vm.sh stop)."
else
    for F in "${N6_FILES[@]}"; do
        if [ -f "$F" ]; then
            if [ "$DO" = 1 ]; then rm -f "$F" && echo "N-6 file removed: $F"
            else echo "N-6 build VM file: $F ($(du -h "$F" 2>/dev/null | cut -f1))"; echo "  (dry-run) rm -f \"$F\""; fi
        fi
    done
    [ -d "$WATARI_DATA/ewdk" ] && [ "$DO" = 1 ] && rmdir "$WATARI_DATA/ewdk" 2>/dev/null || true
fi
# N-8 setup media (tools/spi-kbd/make-setup-media.sh): copy of the winram image with the driver, answer file, BCD copies.
# Default output folder; the script only accepts folders under $WATARI_DATA. Also inside the data folder removed below.
N8DIR="$WATARI_DATA/setup-media-n8"
if [ -d "$N8DIR" ]; then
    if [ "$DO" = 1 ]; then rm -rf "$N8DIR" && echo "N-8 folder removed: $N8DIR"
    else echo "N-8 setup media folder: $N8DIR ($(du -sh "$N8DIR" 2>/dev/null | cut -f1))"; echo "  (dry-run) rm -rf \"$N8DIR\""; fi
fi
# U-30 USB install image and bench runs (tools/usb-install/make-image.sh, usbimage.py). Image files only; also
# inside the data folder removed below.
for U30DIR in "$WATARI_DATA/usb-image" "$WATARI_DATA/run-u30"; do
    [ -d "$U30DIR" ] || continue
    if [ "$DO" = 1 ]; then rm -rf "$U30DIR" && echo "U-30 folder removed: $U30DIR"
    else echo "U-30 folder: $U30DIR ($(du -sh "$U30DIR" 2>/dev/null | cut -f1))"; echo "  (dry-run) rm -rf \"$U30DIR\""; fi
done
[ -d "$HOME/.gnupg" ] && echo "Note: ~/.gnupg was created by 'gpg --verify' on 2026-11-03 (empty keyring); not removed by this script, delete it by hand if you want."

if [ ! -f "$BEFORE" ]; then
    echo "ERRORE: $BEFORE non trovato (disco collegato?). Non posso calcolare la differenza." >&2
    exit 1
fi

# Pacchetti attuali meno quelli di prima = quelli aggiunti da Watari.
ADDED="$(comm -13 <(sort "$BEFORE") <(brew list --formula | sort))"
CASKS_ADDED=""   # i cask non sono usati dal progetto

[ "$DO" = 1 ] && echo "=== ESECUZIONE REALE ===" || echo "=== DRY-RUN (usa --yes per eseguire) ==="
echo "Pacchetti brew aggiunti da Watari:"; echo "$ADDED" | sed 's/^/  /'
echo "Cartella dati: $WATARI_DATA ($(du -sh "$WATARI_DATA" 2>/dev/null | cut -f1))"
echo "Link simbolico temporaneo: /tmp/watari-data"

if [ "$DO" = 0 ]; then
    echo "Comandi che verrebbero eseguiti:"
    # shellcheck disable=SC2086
    [ -n "$ADDED" ] && echo "  brew uninstall $(echo $ADDED | tr '\n' ' ')"
    echo "  brew autoremove   (solo dopo aver controllato cosa propone)"
    echo "  rm -f /tmp/watari-data"
    echo "  rm -rf \"$WATARI_DATA\"   (previa conferma)"
    exit 0
fi

if [ -n "$ADDED" ]; then
    # shellcheck disable=SC2086
    brew uninstall $(echo $ADDED | tr '\n' ' ') || true
fi
rm -f /tmp/watari-data
read -r -p "Cancellare DEFINITIVAMENTE '$WATARI_DATA'? Scrivi 'si' per confermare: " ANS
if [ "$ANS" = "si" ]; then
    rm -rf "$WATARI_DATA"
    echo "Cartella dati cancellata."
else
    echo "Cartella dati NON cancellata."
fi
