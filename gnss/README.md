# Cityman GNSS 1.0 HIDL on Talkman

The legacy msm8994 GPS HAL supplies two kinds of NMEA callbacks. The modem
path [copies exactly the reported number of bytes](https://github.com/LineageOS-UL/android_hardware_qcom_gps/blob/bf8d5049a6318fad4791ebdbb13231ecfb373685/msm8994/loc_api/libloc_api_50001/loc_eng.cpp#L891-L907);
it does not append a terminator. The AP [checksum formatter](https://github.com/LineageOS-UL/android_hardware_qcom_gps/blob/bf8d5049a6318fad4791ebdbb13231ecfb373685/msm8994/loc_api/libloc_api_50001/loc_eng_nmea.cpp#L84-L98)
writes CRLF but excludes the leading dollar sign from its count. The reported
span of a complete AP sentence therefore ends just after CR.

The wrapper copies only the reported span up to its first NUL. For a single
checksummed AP-style sentence ending at CR it appends the LF specified by the
[Android 17 r1 HIDL contract](https://android.googlesource.com/platform/hardware/interfaces/+/refs/tags/android-17.0.0_r1/gnss/1.0/IGnssCallback.hal#181).
It does not change coordinates, fix flags, timestamps, capabilities or AGNSS;
correct NMEA framing is not evidence that the hardware has a position fix.
Do not vendor a patched `libloc_eng.so`.

Host regression test: `atest --host talkman_gnss_nmea_test` in a synced tree, or
from the repository root:

```sh
c++ -std=c++14 -Wall -Wextra -Werror -DTALKMAN_NMEA_STANDALONE -Ignss/1.0/default \
  gnss/1.0/default/tests/NmeaSentenceTest.cpp -o /tmp/talkman-gnss-nmea-test &&
  /tmp/talkman-gnss-nmea-test
```
