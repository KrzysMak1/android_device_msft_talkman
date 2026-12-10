# Talkman single-SIM UIM startup

The Windows MPSS image does not select a primary GW application automatically
and enables halt-subscription. The ordinary Android RIL alone leaves a present
USIM at DETECTED, or at CHECK_PERSONALIZATION even when personalization has
completed and PIN1 is disabled.

`talkman-uim-activate --boot` uses its own QMI client and performs:

1. Real UIM Get Card Status (0x2f), requiring physical slot1, a single selected
   USIM app0 and its actual AID before choosing a missing primary-GW session.
2. Change Provisioning Session (0x38) only when the primary-GW index is 0xffff.
3. Refresh Get Card Status and require completed personalization and an unlocked
   PIN before continuing. It never verifies, changes or guesses PIN/PUK.
4. Get Configuration (0x3a), then Subscription OK (0x40) if halt-subscription is
   enabled and the application is not already truly READY.
5. Refresh actual READY/PIN status, read NAS Get Dual Standby Preference (0x5c),
   and enable the primary radio subscription with NAS 0x4b TLV0x14 only when its
   active-subscriptions mask is zero. Confirm that the resulting mask is1.
   A different nonzero mask is refused on this single-SIM product.

The last request contains session type0 with an empty AID and OK=true. It does
not contain an IMSI. This is a modem protocol handshake, not a synthesized
Android card state. The unmodified libril reports the resulting real READY.

Protocol source: [libqmi commit a96371b6fc0541e2ee13df0d9e0e16cfbe23d0d4](https://github.com/linux-mobile-broadband/libqmi/commit/a96371b6fc0541e2ee13df0d9e0e16cfbe23d0d4).
The NAS mask request is also implemented in
[ipa-netmgr modem lifecycle](https://github.com/EpicLPer/ipa-netmgr/blob/main/src/modem.c)
for the same MPSS.BO.2.5 firmware. On this phone mask0 caused no usable RF;
changing only that mask to1 produced real Orange registration, GSM/EDGE and LTE.
Wire TLVs are decoded with strict bounds; no subscriber identifiers are printed.
Qualcomm CCI/IDL headers retain their original BSD-3-Clause notices.

The normal-kernel startup script launches a bounded oneshot worker alongside
RIL. Android remains available to show PIN prompts. There is no DSDS switch,
NV/identity/firmware write, framework callback replacement or fabricated radio
service. DMS radio power, airplane mode, network preference and mobile-data
settings remain under Android's control. The historical laboratory STEP/HOLD
branch remains unused on ordinary kernels.

Validation and backup records are in `<workspace>/archiwum/telefonia/sim-activation-20261101` relative to
the main workspace. Full ROM images must be rebuilt to include this change;
the current development phone has the explicit vendor files installed.

## SMS response crash and payload diagnostics (2026-11-02)

Do not enable `persist.radio.ril_payload_on` with this legacy Qualcomm RIL.
Real SMS sending reproduced SIGSEGV in
`qcril_log_print_RIL_IMS_SMS_Message+116`, called while formatting a successful
`RIL_SMS_Response`. The SMS reached the other phone, but the formatter treated
response bytes as an IMS request and dereferenced an invalid pointer before
normal completion, killing rild and leaving Android without radio service.
Two earlier handset tombstones have the identical crashing stack.

The supported payload-log switch is now zero in init and before RIL startup,
including the old laboratory path so it cannot re-enable the unsafe formatter.
Ordinary radio diagnostics remain enabled. The original vendor RIL, UIM/NAS
protocol, firmware, calibration and user data are unchanged; no responses or
radio states are fabricated. Both SMS directions and actual MMS transfers
passed after disabling only payload diagnostics. Full case evidence and the
subsequent normal incoming-call UI fix are under
`<workspace>/archiwum/telefonia/mms-network-fix-20261102` in the main workspace.

## Bound discovery of the absent donor LGE NV service (2026-11-02)

The 64-bit donor `libvss_nv_core.so` blocks the RIL initialization thread while
looking for an LGE vendor-specific NV service absent from this handset's MPSS.
The original loop polls 31 times and spends approximately 60 seconds sleeping
and waiting for its notifier, finally reporting that it continues without the
server. Main log records real QMI error -2 and zero advertised instances; radio
requests queue until this completes. This is separate from real UIM activation,
which already completes around 20 seconds after kernel start.

`patch-lgnv-wait.py` accepts only the SHA-verified original 14064-byte AArch64
library and changes one instruction: discovery loop count 31 -> 3. The absent
service now takes approximately four seconds to reach the **same native failure
and cleanup path**. Queries, return values, the service-present path and every
NV operation remain unchanged. It neither supplies an NV client nor claims a
successful connection. The unmodified main Qualcomm RIL and `libril.so` remain
in place; unsafe payload logging remains zero.

Original SHA256: `55db8dad0c46ec66cabae436524a774033817be1e4e3efe736f72fa31f2d1437`.
Patched SHA256: `78d27e3fdbc42f4c3be68377cec7b7fabed6cb9c18905be721e4f64aff176dd7`.
Offset 0xec4: `mov w22,#31` -> `mov w22,#3`. This is specific to the current
RM-1104 64-bit telephony stack, not a global change to QMI timeouts.

Actual boot timing, readback, rollback copy and validation are under
`<workspace>/archiwum/telefonia/radio-registration-speed-20261102` in the main workspace. The phone has
the explicit vendor-file update; older full ROM ZIPs do not contain it.
