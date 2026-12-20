#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CC="${CC:-x86_64-w64-mingw32-gcc}"
LEGACY="${1:-${LEGACY_CORE_DLL:-}}"
EXPECTED_SHA256="c046c20fcf416d40f29aba30e105602dd1037b9099477d0079c7e416ae8884d1"

if [[ -z "$LEGACY" ]]; then
    echo "Usage: LEGACY_CORE_DLL=/path/to/old/wtsapi32.dll $0" >&2
    exit 2
fi
if [[ ! -f "$LEGACY" ]]; then
    echo "Legacy DLL not found: $LEGACY" >&2
    exit 2
fi

ACTUAL_SHA256="$(sha256sum "$LEGACY" | awk '{print $1}')"
if [[ "$ACTUAL_SHA256" != "$EXPECTED_SHA256" ]]; then
    echo "Unexpected legacy DLL SHA-256: $ACTUAL_SHA256" >&2
    echo "This proxy is pinned to the 4.5.0.2015 wtsapi32.dll." >&2
    exit 3
fi

cd "$ROOT"
mkdir -p output
cp -f "$LEGACY" output/xpm_core.dll

"$CC" -shared -s -O2 -Wall -Wextra -Wpedantic \
    -o output/VERSION.dll \
    src/carrier.c src/version_exports.c src/version_stubs.S src/version.def \
    -loleaut32 -Wl,--no-insert-timestamp

sha256sum output/VERSION.dll output/xpm_core.dll
echo "Built output/VERSION.dll and output/xpm_core.dll"
