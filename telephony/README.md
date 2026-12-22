# Lumia 950 UIM startup (ported from lineage-19.1)

The Windows modem firmware does not select the primary GW application by itself
and halts the subscription. Stock rild alone then leaves a present USIM at
DETECTED or CHECK_PERSONALIZATION and the radio without a subscription.

`talkman-uim-activate` uses its own QMI clients to read the card status, open
the primary GW session for the slot 1 USIM, send UIM Subscription OK and enable
the primary radio subscription (NAS 0x4b) when the modem reports mask 0. It
never enters a PIN, never writes NV and never fakes a card state. It was tested
on a phone with LineageOS 19.1; it has not been built or run on Android 17.

On 24 the retry loop of the 19.1 shell wrapper is the `--service` mode, so that
the SELinux domain `cityman_qmi` needs no shell. init starts it with class main,
again when `gsm.sim.state` becomes NOT_READY (init.cityman.services.rc) and after
a modem power-up retry (init.talkman.modem.sh).

Dual SIM models: only slot 1 is handled. The radio wrapper design expects a
helper that also opens the second GW session; that is still open.

Host test: `sh telephony/tests/run.sh`.

The Qualcomm headers in `include/` keep their BSD-3-Clause notices.
