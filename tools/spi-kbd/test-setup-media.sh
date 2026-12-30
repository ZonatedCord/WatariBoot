#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test of make-setup-media.sh's package checks: --dry-run only, nothing is mounted or copied. Needs the data disk
# (tools/env.sh), because --out must lie under it; nothing is written there.
#   tools/spi-kbd/test-setup-media.sh
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
# shellcheck source=../env.sh
source "$HERE/../env.sh" >/dev/null || exit 2
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
: > "$T/img"
PASS=0; FAIL=0
ALL="WatariSpiHid.sys WatariSpiHid.inf watarispihid.cat WatariSpiHid.cer WatariVhfChild.inf"
run() {   # $1 want (accept|refuse), $2 label, rest: files of the package
    local want="$1" label="$2" got=refuse d f; shift 2
    d="$(mktemp -d "$T/pkg.XXXXXX")"
    for f in "$@"; do
        case "$f" in *:empty) : > "$d/${f%:empty}" ;; *) echo x > "$d/$f" ;; esac
    done
    "$HERE/make-setup-media.sh" --driver "$d" --image "$T/img" --out "$WATARI_DATA/setup-media-dryrun-test" --dry-run >/dev/null 2>&1 && got=accept
    if [ "$got" = "$want" ]; then PASS=$((PASS + 1)); echo "ok   $label"; else FAIL=$((FAIL + 1)); echo "FAIL $label (got $got)"; fi
}
# shellcheck disable=SC2086
run accept "complete package" $ALL
run refuse "no catalog" WatariSpiHid.sys WatariSpiHid.inf WatariSpiHid.cer WatariVhfChild.inf
run refuse "no virtual device INF" WatariSpiHid.sys WatariSpiHid.inf watarispihid.cat WatariSpiHid.cer
run refuse "no certificate" WatariSpiHid.sys WatariSpiHid.inf watarispihid.cat
run refuse "another driver's .sys" other.sys WatariSpiHid.inf watarispihid.cat WatariSpiHid.cer WatariVhfChild.inf
run refuse "an empty .sys" WatariSpiHid.sys:empty WatariSpiHid.inf watarispihid.cat WatariSpiHid.cer WatariVhfChild.inf
echo "$PASS passed, $FAIL failed"
[ "$FAIL" = 0 ]
