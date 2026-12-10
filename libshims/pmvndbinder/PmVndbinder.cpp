/*
 * talkman: pm-service (Qualcomm peripheral manager, Android 8 blob) registers
 * vendor.qcom.PeripheralManager on whatever binder ProcessState::self() opens. With the
 * system libbinder that is /dev/binder, while its clients (pm-proxy, rild through
 * libperipheral_client) look it up on /dev/vndbinder. Nobody then votes for the modem and
 * the MPSS stays OFFLINE. Preloaded into pm-service only (init.talkman.rc), this selects
 * /dev/vndbinder before main() runs, as on Android 11.
 */
#include <binder/ProcessState.h>

__attribute__((constructor)) static void talkman_pm_use_vndbinder() {
    android::ProcessState::initWithDriver("/dev/vndbinder");
}
