#!/usr/bin/env bash
# Download LineageOS 24.0 for the Lumia 950 into an empty directory.
# Usage: setup.sh <directory> [--latest]
#   default   the exact LineageOS commits of manifests/lineage-24.0-20261222.xml
#   --latest  whatever lineage-24.0 is today
# Needs `repo`, git-lfs and several hundred GB for sources and a build.
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
top=${1:?usage: $0 <directory> [--latest]}
mode=${2:-}
[[ -z $mode || $mode == --latest ]] || { echo "unknown option: $mode" >&2; exit 2; }
mkdir -p "$top"; cd "$top"
repo init -u https://github.com/LineageOS/android.git -b lineage-24.0 --git-lfs --depth=1 -g default,-darwin,-mips
mkdir -p .repo/local_manifests
cp "$here/talkman.xml" .repo/local_manifests/talkman.xml
if [[ $mode != --latest ]]; then
	cp "$here/lineage-24.0-20261222.xml" .repo/manifests/talkman-pinned.xml
	repo init -m talkman-pinned.xml
fi
[[ -n ${TALKMAN_NO_SYNC:-} ]] && exit 0
repo sync -c -j8 --no-clone-bundle --no-tags
# At talkman-manifests@87a37bb the patcher reports some failures with "FAIL"
# but exits 0. Keep live output and the original nonzero exit (pipefail above).
patch_log=$(mktemp)
trap 'rm -f -- "$patch_log"' EXIT
talkman-manifests/lineageos-24/apply-patches.sh "$PWD" 2>&1 | tee "$patch_log"
# Check the pinned report format, not generic prose or intentional SKIPs.
# A status line is not independent proof that the upstream patch was applied.
awk '
  /^FAIL([[:blank:]]|$)/ { failed = 1 }
  /^(OK|DONE)[[:blank:]]+.+[.]patch$/ { saw_patch = 1 }
  END {
    if (failed) print "setup: patcher reported FAIL; inspect the output above" > "/dev/stderr"
    else if (!saw_patch) print "setup: no successful or already-applied patch reported" > "/dev/stderr"
    if (failed || !saw_patch) exit 1
  }
' "$patch_log"

# Local 19.1 display regression fix, only for the pinned upstream source.
python3 "$here/apply-vsync-poll.py" "$PWD/hardware/qcom-caf/msm8994/display"
