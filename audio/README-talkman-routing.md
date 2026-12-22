# Talkman wired playback on 24.0

The 19.1 reference is `f076a41`; the reviewed 3.10 kernel is
`8acdafb525f3`. Its selected compatibility DTB contains the Tomtom sound
card, the QUAT MI2S DAI (ID 3), and `ti,tas2552` at I²C `0x40`.
The TAS driver provides an explicit `Mono` source. The HAL shipped by the
manifest (`hardware/qcom/audio` at `e54c7e9`) appends the backend suffix
to the playback use case when it requests a mixer path.

The 24.0 change routes both stereo channels to the single loudspeaker;
only wired combination routes enable the speaker and the headphone backends
together. It leaves the existing lower 24.0 amplifier gain, earpiece,
headset, mic controls, calibration, vendor blobs, and audio policy alone.

Offline: `python3 audio/check-talkman-routes.py --kernel /path/to/kernel`.
This expands the XML, verifies each front-end mixer against both kernel DAPM
routes and checks endpoint selection. It does not show that the DSP boots
or that the user can hear sound.

On an actual 24.0 handset, start at low media volume. Play a stereo clip
with separate left and right passages: each must be audible through the
single loudspeaker; with headphones plugged in, the two passages should
remain distinct. After unplugging, repeat on the speaker. Where Android
policy requests the wired-plus-speaker alert route, verify both physical
outputs. Record `adb shell dumpsys media.audio_policy` and
`adb shell dumpsys media.audio_flinger` with the observations. Voice
earpiece, call speaker, wired/built-in microphones and Bluetooth need
separate real tests. No 24.0 hardware observations are claimed here.
