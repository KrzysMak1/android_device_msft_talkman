#!/usr/bin/env bash
# Read-only verification of the pinned R1 vendor/lineage GCC restore postimages.
set -euo pipefail
top=${1:?usage: $0 <source-root>}
cd "$top"
if ! sha256sum --check --strict <<'GCC_RESTORE_SHA256'
0f2c4d0d8f4a6a53c1af2133e4454c338939d32acfa0eb10a4b71daa69bfe8fe  vendor/lineage/build/tasks/kernel.mk
c65a539363f5cd7a624ea0f934000752a50c6c814e0600b0b628abc2c6e302d7  vendor/lineage/config/BoardConfigKernel.mk
GCC_RESTORE_SHA256
then
    echo "setup: pinned R1 vendor/lineage GCC restore postimage mismatch; review the selected source and patch before building" >&2
    exit 1
fi
