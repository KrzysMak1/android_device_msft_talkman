# Talkman legacy IMS on LineageOS 19.1

`ImsResolver` binds `TalkmanImsBridge` through the Android 12L compat
`ImsService` interface. The bridge translates MMTEL sessions and callbacks to
and from the legacy `ims` binder registered by `org.codeaurora.ims`. The vendor
app exchanges IMS protobuf messages with qcril through
`/dev/socket/qmux_radio/rild_ims0` on slot 0. The existing
`imsqmidaemon` and `imsdatadaemon` services provide the companion paths to
the modem.

Both apps are platform-signed and run under `android.uid.phone` in
`com.android.phone`. The vendor APK's existing boot/SIM receiver starts its
service. The bridge retries asynchronously until `ims` appears, reports
feature readiness, and keeps the 12L session ID and config binder stable if the
legacy binder reconnects. The relay passes the original incoming-call
PendingIntent to the vendor app and fans out its registration callbacks to
the compat adapter. A whole `com.android.phone` process restart recreates both
ends through their normal service lifecycles.

The device overlay names the MMTEL provider in TeleService's
`config_ims_mmtel_package` and enables `config_device_volte_available`.
12L discovers compat services by their manifest action and MMTEL metadata.
This branch has no `config_dynamic_bind_ims` resource or consumer. VT, WFC and
emergency IMS are disabled or undisclosed by the bridge. VoLTE availability
still depends on the carrier configuration, GBA when required, user settings
and provisioning. The platform availability check uses a debug override only
when it equals `1`, so the existing properties need no edits.

The `ims` import keeps `/vendor/app/ims/ims.apk` and the existing
`lib/arm64` symlinks to the two JNI libraries in `/vendor/lib64`.
Platform `service_contexts` already maps `ims` to `radio_service`. The
permission XMLs follow the two partitions. The vendor app gets its requested
signature permission through platform signing. The bridge requires
`BIND_IMS_SERVICE` of callers and requests no privileged grants itself.

## Regenerate the port

From the workspace directory that contains `android-19` and `downloads`:

```sh
python3 -I android-19/device/msft/talkman/ims/port_ims_apk.py
```

The script uses the pinned `downloads/bullhead-opm3/ims/ims.apk`, the tree's
baksmali and smali tools, and the built 12L class jars. Temporary files live
in an isolated directory under `/tmp`. The script writes the unsigned
`prebuilt/ims.apk` and [port-report.md](port-report.md). The ROM build signs
the APK with the platform key.

The report records 459 passing reference checks, 82 resolved pre-port
mismatches, zero remaining linkage gaps, and nine logged unsupported
methods. It also records the listener, Binder inheritance and resource ID
changes. The original APK never implemented capability reads. The port
returns unknown/failed on that query and forwards the supported capability
writes. The bridge rejects capability writes outside the vendor's supported
LTE and IWLAN voice/video pairs because the Oreo code can otherwise interpret
unknown capability IDs as voice.

## Phone verification

1. After flashing, check both package installs, then run `adb shell service
   check ims`. Look for the compat bind, vendor connection and the legacy
   session open in the logs. Vendor startup, shared UID and platform signing
   are first-boot checks.
2. In the radio log, check the IMS socket connection, registration request
   and modem registration indication. A ready bridge only confirms that
   telephony can reach the vendor service.
3. Verify an IMS LTE registration and place and receive a normal voice call.
   Confirm LTE stays active and check dial, answer and hang-up callbacks.
   Verify again after reboot or a phone-process restart. Modem IMS NV and
   carrier provisioning are outside this port's scope.

Relevant logcat tags include `ImsResolver`, `ImsServiceControllerCompat`,
`MmTelFeatureCompat`, `ImsManager`, `TalkmanImsBridge`, `TalkmanImsPort`,
`ImsService AutoBoot`, `ImsService`, `ImsServiceSub`, `ImsSenderRxr`,
`ImsConfigImpl` and `RILJ`. Use `adb logcat -b all` for startup and
`adb logcat -b radio` for the modem path. Check `AndroidRuntime` and
`linker` if the phone process exits. Leave VT disabled because Oreo's
video JNI requires a Surface constructor absent from 12L.
