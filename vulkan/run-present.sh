#!/bin/bash
# Talkman Vulkan 1.0 present APK: install + start PresentActivity.
#
# Own SurfaceView (com.talkman.vkpresent), not SystemUI BLAST.
# Does not mka. Does not rewrite the APK. Does not reboot.
# Does not adb shell stop. Does not set ro.hwui.use_vulkan.
# HWUI stays GLES.
#
# Usage: vulkan/run-present.sh
# Serial: set ANDROID_SERIAL (required).

set -eu

SERIAL="${ANDROID_SERIAL:?set ANDROID_SERIAL to the adb serial of your phone}"
TREE="${ANDROID_BUILD_TOP:?run lunch first (ANDROID_BUILD_TOP)}"
PRODUCT="${TREE}/out/target/product/talkman"
PKG="com.talkman.vkpresent"
COMPONENT="${PKG}/.PresentActivity"
QA="${TREE}/out/qa-vulkan-present.log"

adb_s() {
	command adb -s "$SERIAL" "$@"
}

find_apk() {
	local f
	for f in \
		"${PRODUCT}/system/app/talkman-vk-present/talkman-vk-present.apk" \
		"${PRODUCT}/product/app/talkman-vk-present/talkman-vk-present.apk" \
		"${PRODUCT}/obj/APPS/talkman-vk-present_intermediates/package.apk"
	do
		if [ -f "$f" ]; then
			printf '%s\n' "$f"
			return 0
		fi
	done
	find "${TREE}/out/soong/.intermediates/device/msft/talkman/vulkan/app" \
		-name 'talkman-vk-present.apk' -o -name 'package.apk' \
		2>/dev/null | head -n 1
}

if ! command adb -s "$SERIAL" get-state 2>/dev/null | grep -qx device; then
	echo "adb ${SERIAL} is not ready (need state=device). No reboot. No stop."
	exit 2
fi

APK="$(find_apk || true)"
if [ -z "${APK}" ] || [ ! -f "${APK}" ]; then
	cat <<EOF
talkman-vk-present APK not found under ${PRODUCT}.

Build it (this script will not start that build):

  cd ${TREE}
  source build/envsetup.sh
  lunch lineage_talkman-userdebug
  mka talkman-vk-present -j4

Then rerun: ${TREE}/device/msft/talkman/vulkan/run-present.sh

Do not set ro.hwui.use_vulkan. Do not hook SystemUI.
EOF
	exit 3
fi

echo "talkman-vk-present: install -r ${APK} on ${SERIAL}"
echo "start: am start -n ${COMPONENT}"
echo "HWUI stays GLES. ro.hwui.use_vulkan left unset."

adb_s logcat -c || true
adb_s install -r "${APK}"
adb_s shell am start -n "${COMPONENT}"

# SurfaceCreated -> native thread -> first vkQueuePresentKHR.
sleep 4

{
	echo "=== talkman-vk-present ==="
	echo "serial=${SERIAL}"
	echo "apk=${APK}"
	echo "component=${COMPONENT}"
	echo "hwui=GLES (ro.hwui.use_vulkan unset)"
	echo
	echo "=== logcat TalkmanVkPresent:V *:S ==="
	adb_s logcat -d TalkmanVkPresent:V '*:S' || true
	echo
	echo "=== dumpsys window | head ==="
	adb_s shell dumpsys window | head || true
} | tee "${QA}"

echo "wrote ${QA}"
