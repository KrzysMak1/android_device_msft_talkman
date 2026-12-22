# Talkman voice-communication input effects

Register the Qualcomm noise suppressor (NS) for Android's
`VOICE_COMMUNICATION` recording source, not for unprocessed recording or
every call path. This selects a descriptor and an input route; it is not
evidence of measured noise reduction on a phone.

The selected msm8992 audio HAL uses the msm8974 platform source at
`e54c7e978741afce8251acfd738696f48b3f9d68`. With dynamic ECNS not selected,
its NS-only branch selects `handset-mic`, `speaker-mic`, `dmic-endfire` or
`speaker-dmic-endfire` for onboard mics. Their mixer paths resolve to capture
controls on Talkman. NS alone does not request the playback reference. Do
not infer that USB, Bluetooth or a wired headset has the same processing.

Do not register acoustic echo cancellation (AEC) for apps or automatically
apply it here. With AEC enabled, the vendor HAL may request `echo-reference
speaker`, which is missing from this mixer configuration. The 19.1 XML at
`f076a41f20280b1245ff5394fb38c4a926066720` named `QUAT_MI2S_RX` for
`AUDIO_REF_EC_UL1 MUX`, but neither the 19.1 kernel
(`f28c24221938b1ae521377d8180464fdc53a4b64`) nor the selected 24 kernel
(`8acdafb525f38e5f7d60f9faf6bdc116049c174f`) exposes that RX enum value.
Quaternary TX and primary I2S RX are different ports. Keep the existing
descriptor binary interface intact without exposing its AEC entry in the
effects configuration. Restore AEC only once the speaker reference is shown
to work end to end.

Run `python3 audio/check-voice-effects.py` from the device tree to check the
registry and routes. A handset test is still needed for actual microphone
quality, gain, DSP calibration and the installed audio service.
