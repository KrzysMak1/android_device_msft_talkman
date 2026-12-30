#!/usr/bin/env bash
# Download LineageOS 24.0 for the Lumia 950 into an empty directory.
# Usage: setup.sh <directory> [--latest] [--device-ref <full-commit-or-branch>] [--kernel-ref <full-commit-or-branch>] [--health-hidl21-stats] [--power-headroom-result]
#   default   the exact LineageOS commits of manifests/lineage-24.0-20261222.xml
#   --latest  whatever lineage-24.0 is today
# Needs `repo`, git-lfs and several hundred GB for sources and a build.
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
top=${1:?usage: $0 <directory> [--latest] [--device-ref <full-commit-or-branch>] [--kernel-ref <full-commit-or-branch>] [--health-hidl21-stats] [--power-headroom-result]}
shift
mode=
device_ref=
kernel_ref=
health_hidl21_stats=
power_headroom_result=
while (($#)); do
    case "$1" in
        --latest) [[ -z $mode ]] || { echo "duplicate --latest" >&2; exit 2; }; mode=--latest; shift ;;
        --device-ref)
            [[ $# -ge 2 && -z $device_ref ]] || { echo "missing or duplicate --device-ref" >&2; exit 2; }
            device_ref=$(python3 "$here/device-ref.py" canonical "$2") || exit 2
            shift 2 ;;
        --kernel-ref)
            [[ $# -ge 2 && -z $kernel_ref ]] || { echo "missing or duplicate --kernel-ref" >&2; exit 2; }
            kernel_ref=$(python3 "$here/device-ref.py" canonical "$2") || exit 2
            shift 2 ;;
        --health-hidl21-stats)
            [[ -z $health_hidl21_stats ]] || { echo "duplicate --health-hidl21-stats" >&2; exit 2; }
            health_hidl21_stats=1; shift ;;
        --power-headroom-result)
            [[ -z $power_headroom_result ]] || { echo "duplicate --power-headroom-result" >&2; exit 2; }
            power_headroom_result=1; shift ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
done
# Refuse inherited Git overrides before repo can select or update projects.
python3 "$here/verify-patch-sources.py" --check-environment
mkdir -p "$top"; cd "$top"
repo init -u https://github.com/LineageOS/android.git -b lineage-24.0 --git-lfs --depth=1 -g default,-darwin,-mips
mkdir -p .repo/local_manifests
cp "$here/talkman.xml" .repo/local_manifests/talkman.xml
if [[ -n $device_ref || -n $kernel_ref ]]; then
    python3 "$here/device-ref.py" write-selected .repo/local_manifests/talkman.xml "$device_ref" "$kernel_ref"
fi
if [[ $mode != --latest ]]; then
	cp "$here/lineage-24.0-20261222.xml" .repo/manifests/talkman-pinned.xml
	repo init -m talkman-pinned.xml
fi
[[ -n ${TALKMAN_NO_SYNC:-} ]] && exit 0
repo sync -c -j8 --no-clone-bundle --no-tags
device_head=
kernel_head=
if [[ -n $device_ref ]]; then
    device_head=$(python3 "$here/device-ref.py" verify-device-head "$PWD" "$device_ref")
    printf 'Verified device/msft/talkman: %s (%s)\n' "$device_head" "$device_ref"
fi
if [[ -n $kernel_ref ]]; then
    kernel_head=$(python3 "$here/device-ref.py" verify-kernel-head "$PWD" "$kernel_ref")
    printf 'Verified kernel/mmo/msm8994: %s (%s)\n' "$kernel_head" "$kernel_ref"
fi
# Verify the pinned patch sources themselves before the external patcher walks them.
python3 "$here/verify-patch-sources.py" "$PWD"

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

# The external patcher can report OK even if its nested fallback did not finish.
# For the pinned R1 vendor/lineage checkout, require the exact GCC restore result.
if [[ $mode != --latest ]]; then
    bash "$here/verify-kernel-gcc-restore.sh" "$PWD"
    # The selected legacy Bluetooth filter needs the existing unprefixed transport patch.
    python3 "$here/verify-patch-sources.py" --verify-bt-postimage "$PWD"
else
    echo "setup: --latest vendor/lineage GCC restore postimage is not verified by the pinned R1 check" >&2
    echo "setup: --latest Bluetooth old-filter postimage is not verified by the pinned check" >&2
fi

# Local 19.1 display regression fix, only for the pinned upstream source.
python3 "$here/apply-vsync-poll.py" "$PWD/hardware/qcom-caf/msm8994/display"

# R1 installd needs ordinary file copy on kernels without copy_file_range.
python3 "$here/apply-installd-copy-fallback.py" "$PWD/frameworks/native"

# Do not send gain-dependent calibration if the ACDB loader did not initialize.
python3 "$here/apply-audio-gain-cal.py" "$PWD/hardware/qcom/audio"

# Release an already-open HWDEP descriptor if the loader lacks its optional callback.
python3 "$here/apply-audio-hwdep-close.py" "$PWD/hardware/qcom/audio"

# Do not load optional undeclared HIDL audio implementations.
python3 "$here/apply-audio-optional-hidl.py" "$PWD/hardware/interfaces"

# Claim the legacy static RGB triggers only on an explicit lit framework state.
python3 "$here/apply-rgb-static-trigger.py" "$PWD/hardware/lineage/interfaces"

# Keep optional hardware-properties thermal queries independent of HAL startup.
# Like the other local stages, require the pinned ancestry and exact source even with --latest.
python3 "$here/apply-optional-thermal-query.py" "$PWD/frameworks/base"

# Opt-in only: preserve the HIDL 2.1 direct stats snapshot on the pinned base.
# This changes the shared framework checkout; skipping the flag never reverts it.
if [[ -n $health_hidl21_stats ]]; then
    python3 "$here/apply-health-hidl21-stats.py" "$PWD/frameworks/base"
fi

# Opt-in only: report unserviceable PowerHAL headroom requests honestly.
# This changes the shared QTI checkout; skipping the flag never reverts it.
if [[ -n $power_headroom_result ]]; then
    python3 "$here/apply-power-headroom-result.py" "$PWD/vendor/qcom/opensource/power"
fi

# Recheck the concrete checkout selected before applying patches. In particular,
# a selected branch must not silently resolve to a different commit by the end.
if [[ -n $device_head ]]; then
    python3 "$here/device-ref.py" verify "$PWD" "$device_head"
fi
if [[ -n $kernel_head ]]; then
    python3 "$here/device-ref.py" verify-kernel "$PWD" "$kernel_head"
fi
