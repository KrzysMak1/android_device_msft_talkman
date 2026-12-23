# Telephony, data, audio and connectivity: lineage-19.1 to 24

State of the port of the Lumia 950 (talkman) fixes. **Nothing here was built or
booted on Android 17.** "Already in 24" means the source in this branch does the
same thing or does not need it, not that it was seen working.

States: ported, already in 24, not applicable, needs phone, open. "19.1:" names a
file of the lineage-19.1 device tree; other paths are in this tree.

## Telephony and data

| 19.1 item | State | Reason and paths |
|---|---|---|
| UIM session, Subscription OK, NAS radio mask (19.1: `telephony/talkman_uim_activate.c`, `talkman-uim-start.sh`) | ported | The modem does not do this itself. Now `telephony/`, service `vendor.talkman-uim-activate` in `rootdir/etc/init.talkman.rc`. Single SIM only. |
| Restart it when SIM is NOT_READY (19.1: `rild.legacy.rc`) | ported | `rootdir/etc/init.cityman.services.rc`; also after a modem retry in `init.talkman.modem.sh`. |
| Second SIM slot on RM-1116/RM-1118 | open | The radio wrapper design (`radio/README.md`) expects the bootstrap to open the second GW session. The 19.1 helper handles slot 1 and expects NAS mask 1. |
| LG NV wait shortened (19.1: `telephony/patch-lgnv-wait.py`) | open | Boot time only (about 60 s until radio requests are served on 19.1 without it). `libcityman_ril_init` is an empty stand-in. The fix on 19.1 patches a vendor blob, which belongs to the vendor tree. |
| `libcityman_ds_target` | not applicable | msm8994 platform override for the 950 XL. Empty stand-in (`libshims/cityman_ril_stub.c`) so the build and any blob that lists it still work. |
| `cityman-ims-profile` | not applicable | Writes a modem IMS profile; no longer requested in `device.mk`. |
| SMS crash with RIL payload logging (19.1: `rild.legacy.rc`, `talkman-rild-wait.sh`) | ported | `persist.radio.ril_payload_on 0` in `init.talkman.rc`. |
| `persist.radio.no_wait_for_card=1` | ported | Same place. |
| `persist.radio.force_nw_search=1` (19.1: `system.prop`) | needs phone | Added during bring-up; no test shows the effect without it. Add only if registration stalls. |
| Rest of `talkman-rild-wait.sh`, `iradio-on/` | not applicable | Laboratory bring-up (MBA hold, bind mounts, helper HIDL client). On a normal kernel the script only set the two properties above, `multisim=ss`, started the UIM helper and rild. 24 starts rild from init and retries the modem in `init.talkman.modem.sh`. |
| qcril.db recovery (19.1: `init.talkman.qcril-recover.*`) | already in 24 | 24 copies `/system/etc/qcril.db` on every boot. Added: remove old `-journal/-wal/-shm` first. Whether `vendor_init` may write there when enforcing is not verified. |
| `ss` multisim property | already in 24 | `init.talkman.simconfig.sh` leaves it empty (one slot) on single SIM models. |
| Calls stuck: qcril blocked in AudioSystem (19.1: `libshims/libaudioclient`, audio HIDL forwarding) | already in 24, needs phone | `libshims/audiosystem_vendor_shim.cpp` returns at once, so qcril cannot block. 19.1 needed qcril's parameters to reach the audio HAL; 24 instead lets the HAL start the voice use case itself (`AUDIO_FEATURE_ENABLED_MULTI_VOICE_SESSIONS := false` in `BoardConfig.mk`). Check two-way audio. |
| Requests left pending in RILJ (19.1: `patches/frameworks/opt/telephony`, rilcalls patch 0002) | ported | Same class of bug in the 1.4 wrapper: `radio/radio/Radio.cpp` now answers them. Check: `radio/radio/tests/check-replies.py`. |
| IMS binder state reset (19.1: `patches/frameworks/opt/net/ims`) | not applicable | For the 12L framework. |
| `ims/` (Qualcomm ims.apk port, compat bridge) | not applicable | 24 uses phh's stack (`packages/apps/PhhIms`). |
| VoLTE | open | 19.1: the modem has no IMS profile for the tested carrier (260-03) and refuses writes. That is about the Qualcomm stack. PhhIms does SIP on the Android side, so the result does not carry over; it was tried only on the 950 XL with 222-50. `persist.dbg.volte_avail_ovr` is now 0, but `config_device_volte_available` and the CarrierConfig list (includes 260-01/02/03/05/06/34) still offer VoLTE. On the phone, check that calls still go circuit switched when IMS does not register. If not, turn it off for those carriers. |
| `dataservices/rmnetctl` | already in 24 | `dataservices/`, requested in `device.mk`. |
| netmgrd, qmuxd, per_mgr, per_proxy services | already in 24, needs phone | `init.talkman.rc`. The 19.1 vndbinder preload for `pm-service` is not needed by design on a Treble vendor; not verified. |
| `persist.radio.*`, `ro.telephony.*`, `vendor.rild.libpath` | already in 24 | `system.prop`. |
| HIDL radio 1.4 on Android 17 telephony | open | The branch relies on it; not checked here. |

## Audio

| 19.1 item | State | Reason and paths |
|---|---|---|
| Speaker amplifier gain (19.1: `audio/mixer_paths.xml`, `TAS2552 Volume` 18 = 11 dB) | already in 24 | 24 uses 15, which is lower. Not raised. Too much current resets the phone; the battery guard is a kernel setting (19.1 `changes.md`). The 24 kernel must keep it: needs phone. |
| Headphones on `SLIMBUS_0_RX`, no `headphones` backend tag | already in 24 | `audio/audio_platform_info.xml`; the remaining `SLIMBUS_5` names are the `_TX` capture used by sound trigger. |
| Speaker and dual wired routing, SCO ringer aliases, NS-only capture | already in 24 | Integrated earlier; `audio/check-talkman-routes.py`, `audio/check-voice-effects.py`. |
| Mixer path references | ported | New `audio/check-mixer-refs.py`. There are no playback paths for `speaker-and-bt-sco-wb`; wideband HFP is off. |
| HWDEP descriptor lifetime | ported | The generic audio HAL now closes the open descriptor if `acdb_loader_get_calibration` is unavailable. The change is limited to that early return. The pinned 24 loader exports this symbol in both ABIs; the fix does not establish a leak on the phone or ACDB compatibility. |
| ACDB files and IDs (19.1: Windows ACDB, HAL patch `patches/hardware/qcom/audio`) | open | 24 loads the Cityman ACDB files (`system.prop`) with Cityman IDs. On 19.1 a loader and kernel ABI mismatch crash-looped the audio HAL (19.1 `changes.md`), and talkman needed its own ACDB and a HAL change. Check on the first boot that the loader initialises and the HAL does not restart. |
| ACDB IDs for the microphones (6, 13, 4, 52) | not applicable | They name entries of the Windows ACDB, which 24 does not load. |
| `audio_output_policy.conf` | not applicable | 24 uses the XML audio policy. |
| Audio policy, sound trigger, effects, `voice_processing/` | already in 24 | Cityman/24 versions; no talkman-only fix found that they lack. |

## Wi-Fi, Bluetooth, NFC, GPS

| 19.1 item | State | Reason and paths |
|---|---|---|
| No sample MAC addresses in `WCNSS_qcom_cfg.ini` | ported | `wifi/WCNSS_qcom_cfg.ini`. |
| Wi-Fi MAC and BT address from persist/DPP | already in 24 | `rootdir/etc/init.talkman.wlan.sh`, `ro.bt.bdaddr_path`. |
| 2x2 receive antennas | already in 24 | `tools/check-wifi-rx-config.py`. |
| PCIe root complex of the Wi-Fi chip | not applicable | Kernel device tree (19.1 uses PCIe0); no device-tree side setting. |
| Supplicant overlays `pmf=0`, `sae_pwe=0`; no SAE/SoftAP SAE; no MAC randomisation (19.1: `wifi/*supplicant*`, overlay) | needs phone | 24 has only `config_wifiSaeUpgradeEnabled=false`. Check SoftAP, joining WPA2/WPA3 mixed networks and P2P. Recent Android reads Wi-Fi overlays from a module RRO, so the old-style entries may have no effect. |
| `hostapd.conf`, `hostapd_overlay.conf` | not applicable | The framework writes the hostapd configuration. |
| `bluetooth/bt_vendor.conf`, `bdroid_buildcfg.h`, `init.talkman.bt.sh` | already in 24, needs phone | `system.prop` (`vendor.qcom.bluetooth.soc=rome`), `init.talkman.wlan.sh` creates the address. `bt_vendor.conf` of the vendor tree could not be checked. |
| NFC configs and stack selection | already in 24 | `nfc/`, `tools/test-nfc-stack.py`. |
| `gps.conf` | needs phone | SUPL, NTP and XTRA come from the framework overlay. `CAPABILITIES` is 0x31 (19.1: 0x33, which adds MSB). An outdoor fix was never confirmed on 19.1 either. |
| GNSS HAL NMEA and debug text | already in 24 | `gnss/`, host tests. |

## Time, USB

| 19.1 item | State | Reason and paths |
|---|---|---|
| TimeKeep, `time-services/` headers | already in 24 | `device.mk`. |
| adb/diag/rmnet USB compositions | already in 24, needs phone | `rootdir/etc/init.talkman.usb.rc`. |
| `init.talkman.usb.sh` (forces dwc3 peripheral mode) | open | Not part of the modem. Port if USB does not enumerate. |

## SELinux

Only one new label: `/vendor/bin/talkman-uim-activate` runs in the existing
`cityman_qmi` domain (`sepolicy/file_contexts`). Not compiled.
