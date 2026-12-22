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

## Normal ringer: speaker plus Bluetooth SCO

The selected R1 framework (`frameworks/av` at `a4cbc7eac824`,
`services/audiopolicy/enginedefault/src/Engine.cpp`) may ask for speaker and
SCO together for sonification when SCO is preferred for calls and the ringer
is in normal mode. The vibrate-mode SCO-only branch is separate. This
product declares Speaker, not Speaker Safe, and permits the three primary
PCM mix ports (primary, raw and deep buffer) on both Speaker and SCO sinks.

The selected CAF audio HAL (`e54c7e978741`) does not synthesize the mixer
graph by splitting this combined usecase. It can split the physical
endpoints in `enable_snd_device`, but `enable_audio_route` still uses the
combined sound device: `platform_add_backend_name` appends its configured
suffix (`speaker-and-bt-sco`) to the usecase. The three resulting literal
names were missing. These narrowband PCM aliases reuse the existing
speaker (QUAT) and SCO (secondary AUX PCM) legs on frontends 5, 3 and 1
respectively. They do not enable speaker for SCO-only calls or change A2DP,
codec negotiation, mixer gains or telephony paths.

The 19.1 XML at `f076a41f2028` also used the forward backend suffix. Its
reversed `bt-sco-and-speaker` aliases for primary/deep mixed the correct
physical legs, but do not match the names requested by the current CAF
HAL; copying them verbatim would not fix this. Historical XML alone does
not prove combined ringtone behavior on a handset.

Use the checker above for the three names, their fully expanded controls,
SCO-only isolation and kernel legs. For the physical test use a paired
classic headset: in normal ringing mode compare both intended outputs with
19.1; in vibrate/SCO-only mode confirm no loudspeaker audio leaks. Switching
back to A2DP after the call is a separate test.
