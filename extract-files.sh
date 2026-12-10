#!/bin/bash
#
# Copy proprietary blobs listed in proprietary-files.txt from a dump (or adb)
# into vendor/msft/talkman/proprietary. Destinations match PRODUCT_COPY_FILES.
#
# Usage:
#   ./extract-files.sh /path/to/dump
#   ./extract-files.sh                 # adb pull
#
# Dump layout: system/, vendor/, product/ as on-device (or AOSP out).
# Refuses leftover dump dests even if the dump has them: imx377 / ov5693 /
# nanohub / FPC / OMADM / LGE entitlement / libsensor_lge_cal /
# libactuator_lc898212xd / bullhead privapp. mot_imx230 dests are vendor/lib
# only (32-bit).
#
# The ban is on libactuator_lc898212xd, not on lc898212xd: libmmcamera_mot_imx230.so
# names its actuator "mot_lc898212xd", so a clark libactuator_mot_lc898212xd.so
# is wanted if a dump ever has one. The bare libactuator_lc898212xd*.so trio is
# bullhead's and nothing on this image names it.
# libgoog_eis_armeabi-v7a.so and libgoog_rownr.so are NOT banned: they are
# literal dlopen() names in libmmcamera2_imglib_modules.so and
# libmmcamera_imglib.so, both of which ship, and vendor.prop sets
# persist.camera.eis.enable=1.
#
# SPDX-License-Identifier: Apache-2.0

set -euo pipefail

DEVICE=talkman
VENDOR=msft

MY_DIR="${BASH_SOURCE%/*}"
if [[ ! -d "${MY_DIR}" ]]; then MY_DIR="${PWD}"; fi
MY_DIR="$(cd "${MY_DIR}" && pwd)"

ANDROID_ROOT="$(cd "${MY_DIR}/../../.." && pwd)"
OUT_BASE="${ANDROID_ROOT}/vendor/${VENDOR}/${DEVICE}/proprietary"
if [[ ! -d "$(dirname "${OUT_BASE}")" ]]; then
  OUT_BASE="$(cd "${MY_DIR}/../android_vendor_msft_talkman" && pwd)/proprietary"
fi
LIST="${MY_DIR}/proprietary-files.txt"

SRC="${1:-}"

BANNED='imx377|ov5693|nanohub|activity\.napp|double_twist\.napp|pickup_gesture\.napp|sig_motion\.napp|napp_list\.cfg|fpctzappfingerprint|fingerprint\.bullhead|lib_fpc_tac_shared|context_hub\.default|omadm|OMADM|DCMO|DMConfigUpdate|com\.android\.omadm|whitelist_com\.android\.omadm|entitlement|com\.lge\.entitlement|LifeTimer|lib64/libmmcamera_mot_imx230|lib64/libchromatix_mot_imx230|libsensor_lge_cal|sensors\.qcom|sensors\.ssc|libactuator_lc898212xd|brcb032gwz|m24c64s|experimental2016|tof\.vl6180|activity_recognition|privapp-permissions-bullhead'

if [[ ! -f "${LIST}" ]]; then
  echo "missing ${LIST}" >&2
  exit 1
fi

mkdir -p "${OUT_BASE}"

# Runtime vendor aliases for exactly these files now point to system storage.
# Their proprietary source paths stay vendor/firmware/<name>.
MODEM_FIRMWARE_FILES=(
  modem.mdt modem.b00 modem.b01 modem.b03 modem.b04 modem.b05 modem.b06
  modem.b07 modem.b08 modem.b09 modem.b10 modem.b11 modem.b12 modem.b13
  modem.b14 modem.b18 modem.b19 modem.b20 modem.b22
)

# Resolve every offline symlink inside the supplied dump. Absolute link targets
# are rooted in the dump, never in the host's /system or another host path.
resolve_dump_file() {
  python3 - "$@" <<'PY'
import os, pathlib, sys

root = pathlib.Path(sys.argv[1]).resolve(strict=True)
for relative in sys.argv[2:]:
    current = root
    pending = list(pathlib.PurePosixPath(relative).parts)
    links = 0
    valid = True
    while pending:
        part = pending.pop(0)
        if part in ("", ".", "/"):
            continue
        if part == "..":
            if current == root:
                valid = False
                break
            current = current.parent
            continue
        candidate = current / part
        try:
            if candidate.is_symlink():
                links += 1
                if links > 40:
                    valid = False
                    break
                target = os.readlink(candidate)
                if target.startswith("/"):
                    current = root
                pending = list(pathlib.PurePosixPath(target).parts) + pending
            else:
                current = candidate
        except OSError:
            valid = False
            break
    if valid and current.is_file() and not current.is_symlink():
        print(current)
        sys.exit(0)
sys.exit(1)
PY
}

copy_one() {
  local dest="$1"
  dest="${dest#/}"
  if echo "${dest}" | grep -Eqi "${BANNED}"; then
    echo "skip leftover dest ${dest}" >&2
    return 0
  fi
  # device.mk ships configs/privapp-permissions-talkman.xml (no LGE).
  # Dump dest would restore leftover bullhead LGE entitlement grants.
  if echo "${dest}" | grep -Eqi 'privapp-permissions-talkman'; then
    echo "skip leftover dest ${dest}" >&2
    return 0
  fi

  local src_file="" storage="" name
  for name in "${MODEM_FIRMWARE_FILES[@]}"; do
    if [[ "${dest}" == "vendor/firmware/${name}" ]]; then
      storage="system/etc/firmware/talkman/${name}"
      break
    fi
  done
  local -a source_paths=()
  if [[ -n "${storage}" ]]; then
    # Normal dump and system-as-root layouts; prefer the real system payload.
    source_paths+=("${storage}" "system/${storage}")
  fi
  source_paths+=("${dest}" "system/${dest}")
  if [[ -n "${SRC}" ]]; then
    if ! src_file="$(resolve_dump_file "${SRC}" "${source_paths[@]}")"; then
      echo "missing in dump: ${dest}" >&2
      return 1
    fi
  else
    local tmp relative pulled=0
    tmp="$(mktemp)"
    for relative in "${source_paths[@]}"; do
      if adb pull "/${relative}" "${tmp}" >/dev/null 2>&1; then
        pulled=1
        break
      fi
    done
    if [[ "${pulled}" -eq 0 ]]; then
      rm -f "${tmp}"
      echo "missing on device: ${dest}" >&2
      return 1
    fi
    src_file="${tmp}"
  fi

  # Map installed dest -> vendor tree path used by talkman-*.mk.
  local out="${OUT_BASE}/${dest}"
  case "${dest}" in
    vendor/etc/camera/*)
      out="${OUT_BASE}/etc/camera/${dest#vendor/etc/camera/}"
      ;;
    system/etc/camera/*)
      out="${OUT_BASE}/etc/camera/${dest#system/etc/camera/}"
      ;;
    vendor/etc/thermal-engine-8992.conf)
      out="${OUT_BASE}/etc/thermal-engine-8992.conf"
      ;;
    vendor/*) out="${OUT_BASE}/${dest}" ;;
    product/*) out="${OUT_BASE}/${dest}" ;;
    system/etc/*) out="${OUT_BASE}/etc/${dest#system/etc/}" ;;
    system/lib/*) out="${OUT_BASE}/lib/${dest#system/lib/}" ;;
    system/lib64/*) out="${OUT_BASE}/lib64/${dest#system/lib64/}" ;;
  esac
  # Daemons listed as vendor/bin in the extract list are installed from
  # proprietary/bin (not proprietary/vendor/bin) in talkman-vendor.mk.
  case "${dest}" in
    vendor/bin/ATFWD-daemon|vendor/bin/btnvtool|vendor/bin/cnd|vendor/bin/cnss-daemon|vendor/bin/ims_rtp_daemon|vendor/bin/imsdatadaemon|vendor/bin/imsqmidaemon|vendor/bin/irsc_util|vendor/bin/loc_launcher|vendor/bin/location-mq|vendor/bin/lowi-server|vendor/bin/msm_irqbalance|vendor/bin/thermal-engine|vendor/bin/netmgrd|vendor/bin/nl_listener|vendor/bin/pm-proxy|vendor/bin/pm-service|vendor/bin/qmakernote-xtract|vendor/bin/qmuxd|vendor/bin/rmt_storage|vendor/bin/subsystem_ramdump)
      out="${OUT_BASE}/bin/${dest#vendor/bin/}"
      ;;
  esac
  # Same for the loc QMI libs: the donor ships them in /system/lib*, but the
  # GNSS HAL, loc_launcher and libizat_core that dlopen them are all vendor
  # processes, so talkman-vendor.mk installs them to vendor from
  # proprietary/lib*.
  case "${dest}" in
    vendor/lib/libloc_api_v02.so|vendor/lib/libloc_ds_api.so)
      out="${OUT_BASE}/lib/${dest#vendor/lib/}"
      ;;
    vendor/lib64/libloc_api_v02.so|vendor/lib64/libloc_ds_api.so)
      out="${OUT_BASE}/lib64/${dest#vendor/lib64/}"
      ;;
  esac

  mkdir -p "$(dirname "${out}")"
  cp -f "${src_file}" "${out}"
  if [[ -z "${SRC}" ]]; then
    rm -f "${src_file}"
  fi
  echo "extracted ${dest} -> ${out}"
}

fail=0
while IFS= read -r line || [[ -n "${line}" ]]; do
  line="${line%%$'\r'}"
  case "${line}" in
    ''|\#*) continue ;;
  esac
  if ! copy_one "${line}"; then
    fail=1
  fi
done < "${LIST}"

if [[ "${fail}" -ne 0 ]]; then
  echo "extract-files.sh: some blobs were missing (real dump required, no sim)." >&2
  exit 1
fi

# Keep parameter GET distinct from the kernel's G_SESSION_ID control. The
# patch rejects unknown donors and is idempotent for a pull from this ROM.
python3 "${MY_DIR}/camera/compat/patch_getparm_dispatch.py" \
  "${OUT_BASE}/vendor/lib/liboemcamera.so"

# Preserve original AF/PLT addresses while adding the guarded AUTO AWB bridge.
# Accept only the pinned donor or this exact already-patched output.
python3 "${MY_DIR}/camera/windows_awb/patch_stats_awb.py" \
  "${OUT_BASE}/vendor/lib/libmmcamera2_stats_modules.so" \
  "${OUT_BASE}/vendor/lib/libmmcamera2_stats_modules.so"

# The integrated original-AF core from this ROM/checkpoint is required. Route
# only its pinned undefined AIS import to the transparent native-timing bridge.
# This rejects an unknown donor rather than relocating verified AF addresses.
python3 "${MY_DIR}/camera/windows_aec/patch_ais_import.py" \
  "${OUT_BASE}/vendor/lib/libmmcamera2_q3a_core.so" \
  "${OUT_BASE}/vendor/lib/libmmcamera2_q3a_core.so"

# Keep the native AEC callbacks and decisions, with a lifetime-tracked sensor
# configuration observer for global original AWB during public manual AE.
# Equal-length/equal-GNU-hash rename preserves all native code and addresses.
python3 "${MY_DIR}/camera/windows_aec/patch_aec_callbacks.py" \
  "${OUT_BASE}/vendor/lib/libmmcamera2_q3a_core.so" \
  "${OUT_BASE}/vendor/lib/libmmcamera2_q3a_core.so"

"${MY_DIR}/setup-makefiles.sh"
