#!/usr/bin/env bash
# Apply the display colour patches in patches/ to a synced LineageOS 24.0 tree.
# Idempotent: a patch that is already applied is skipped.
# Usage: ./apply-patches.sh /path/to/lineage-24.0
# Then build with TALKMAN_DISPLAY_PATCHES=true (docs/port/display.md).
set -uo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
# camera-clark/apply-patches.sh reuses this loop with its own patch directory.
patches=${TALKMAN_PATCH_DIR:-$here/patches}
cd "${1:?usage: $0 <lineage-24.0 tree>}" || exit 1
rc=0
while IFS= read -r p; do
	dir=$(dirname "${p#"$patches"/}")
	name=$dir/$(basename "$p")
	if git -C "$dir" apply -R --check "$p" 2>/dev/null; then
		echo "DONE  $name"
	elif git -C "$dir" apply --check "$p" 2>/dev/null && git -C "$dir" apply "$p"; then
		echo "OK    $name"
	else
		echo "FAIL  $name"
		rc=1
	fi
done < <(find "$patches" -name '*.patch' | sort)
exit $rc
