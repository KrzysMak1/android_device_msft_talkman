#!/usr/bin/env bash
# Apply the AOSP / LineageOS 19.1 patch series of the Lumia 950 (talkman) port.
#
#   device/msft/talkman/patches/apply.sh [-n] [-c] [ANDROID_ROOT]
#
#   -n   dry run: only check that every patch applies (or is already applied)
#   -c   leave the changes uncommitted in the working tree (git apply) instead of
#        making one commit per patch (git am)
#
# ANDROID_ROOT defaults to the source tree this device folder lives in. Series live in
# patches/<project path>/NNNN-*.patch, for example patches/frameworks/base/0001-*.patch, and are
# made against the LineageOS lineage-19.1 commit named in patches/BASES.txt. A patch that is
# already in the tree is skipped, so the script can be run again. See patches/README.md.
#
# SPDX-License-Identifier: Apache-2.0
set -euo pipefail

DRY=0
COMMIT=1
while getopts "nc" o; do
  case "$o" in
    n) DRY=1 ;;
    c) COMMIT=0 ;;
    *) echo "usage: $0 [-n] [-c] [ANDROID_ROOT]" >&2; exit 2 ;;
  esac
done
shift $((OPTIND - 1))

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
DEVICE="$(dirname "$HERE")"
ROOT="${1:-$(cd "$DEVICE/../../.." && pwd)}"

if [[ ! -d "$ROOT/frameworks/base" ]]; then
  echo "ANDROID_ROOT $ROOT does not look like an Android source tree (no frameworks/base)." >&2
  exit 1
fi

declare -A BASE
if [[ -f "$HERE/BASES.txt" ]]; then
  while read -r proj sha _rest; do
    [[ -z "${proj:-}" || "$proj" == \#* ]] && continue
    BASE["$proj"]="$sha"
  done < "$HERE/BASES.txt"
fi

applied=0 skipped=0 failed=0 missing=0
while read -r proj; do
  dir="$ROOT/$proj"
  if [[ ! -e "$dir/.git" ]]; then
    echo "[skip] $proj: not a git project in $ROOT"
    missing=$((missing + 1))
    continue
  fi
  # git am needs a committer identity; use a neutral one only where none is configured.
  if [[ -z "$(git -C "$dir" config user.name || true)" || -z "$(git -C "$dir" config user.email || true)" ]]; then
    export GIT_COMMITTER_NAME="talkman patches" GIT_COMMITTER_EMAIL="talkman-patches@localhost"
  else
    unset GIT_COMMITTER_NAME GIT_COMMITTER_EMAIL
  fi
  head="$(git -C "$dir" rev-parse HEAD)"
  want="${BASE[$proj]:-}"
  if [[ -n "$want" && "$head" != "$want"* ]]; then
    echo "[warn] $proj: HEAD is ${head:0:12}, patches were made on ${want:0:12}; they may need a manual merge"
  fi
  for p in "$HERE/$proj"/[0-9][0-9][0-9][0-9]-*.patch; do
    name="$proj/$(basename "$p")"
    if git -C "$dir" apply --check -R "$p" >/dev/null 2>&1; then
      echo "[have] $name"
      skipped=$((skipped + 1))
    elif git -C "$dir" apply --check "$p" >/dev/null 2>&1; then
      if [[ $DRY -eq 1 ]]; then
        echo "[ok]   $name applies"
      elif [[ $COMMIT -eq 1 ]]; then
        git -C "$dir" am --quiet --no-gpg-sign "$p" >/dev/null
        echo "[done] $name"
      else
        git -C "$dir" apply "$p"
        echo "[done] $name (uncommitted)"
      fi
      applied=$((applied + 1))
    else
      echo "[FAIL] $name does not apply (base differs?)" >&2
      failed=$((failed + 1))
      break
    fi
  done
done < <(cd "$HERE" && find . -mindepth 2 -name '[0-9][0-9][0-9][0-9]-*.patch' -printf '%h\n' | sed 's|^\./||' | sort -u)

# Settings > Display > Color profile: four preview pictures that are not part of the patch.
SETTINGS="$ROOT/packages/apps/Settings/res/drawable-nodpi"
if [[ $DRY -eq 0 && -d "$SETTINGS" && -f "$ROOT/packages/apps/Settings/res/layout/lumia_color_preview.xml" ]]; then
  for i in 1 2 3 4; do
    jpg="$DEVICE/extract/out/lumia_color_preview_$i.jpg"
    if [[ -f "$jpg" ]]; then
      rm -f "$SETTINGS/lumia_color_preview_$i.png"
      cp -f "$jpg" "$SETTINGS/lumia_color_preview_$i.jpg"
    elif [[ ! -f "$SETTINGS/lumia_color_preview_$i.jpg" && ! -f "$SETTINGS/lumia_color_preview_$i.png" ]]; then
      echo "[note] lumia_color_preview_$i.jpg not extracted: writing a grey placeholder (see docs/EXTRACT.md)"
      python3 -I - "$SETTINGS/lumia_color_preview_$i.png" <<'PY'
import struct, sys, zlib
w = h = 16
raw = b''.join(b'\x00' + b'\x80\x80\x80' * w for _ in range(h))
def chunk(t, d):
    c = struct.pack('>I', len(d)) + t + d
    return c + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
png = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) \
    + chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b'')
open(sys.argv[1], 'wb').write(png)
PY
    fi
  done
fi

echo
echo "applied: $applied, already present: $skipped, failed: $failed, projects missing: $missing"
[[ $failed -eq 0 ]]
