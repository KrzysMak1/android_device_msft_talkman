#!/usr/bin/env bash
# Apply the camera patches in patches/ to a synced LineageOS 24.0 tree.
# Idempotent: a patch that is already applied is skipped.
# Usage: ./apply-patches.sh /path/to/lineage-24.0
# Needed before a TALKMAN_CAMERA_FAMILY=clark build (docs/port/camera.md).
# The loop is the one of display/apply-patches.sh.
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
export TALKMAN_PATCH_DIR=$here/patches
exec bash "$here/../display/apply-patches.sh" "$@"
