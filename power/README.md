# Original Microsoft charger and Android shutdown cooperation
ET.** On 2026-11-02
the user confirmed that removing the cHE HANDS
with negative battery current and no normal exit, followed by a USB-powered
entry that exited on a long power-button press. Both runtime helper/init files
were removed and the exact original BCD restored. The faster-network repair
was preserved. The package is removed from device.mkp.cfg and
Windows `boot.battery*.bmpx` assets remain. The BCD must enable OffModeCharging
(`26000512=01`) and remove the skip-charging sentinel from ChargeThreshold
(`25000510=05`, rather than ff). These two settings were separately backtive BootFlow is
insufficient; missing/external power med up,
prepared and read back against the handset's EFIESP; they persist across Android
system/vendor updates. Do not overwrite the whole EFI partition fromtered the
real OEM charger, but after later normal boots the flag returned to zero.
 guarded
off by default. Do not install or enable this prototype on the phone. and its module islled Microsoft Mobile
Startup off-mode charging program. It does not render an Androidharger caused a Microsoft-logo reboot
loop which persisted across battery removal; booting with USB allowed recovery.
The firmware log contains repeated off-mode entries about six seconds apart,
**FAILED EXPERIMENT — DISABLED AND REMOVED FROM T battery UI,
alter battery measurements, change charger currents or replace OEM firmware.

On this RM-1104 the original Mobile Startup, ChargerDxe, PmicChargerAp

The notes below describe the failed prototype for offline investigation, not
a working or qualified charging feature. Merely arming naust be ha an old ROM.

Mobile Startup also checks the transient global BootFlowBatteryChargingMode
flag, bit22 of global `25000aaa`. Merely enabling the persistent option does not
set that flag after Android powers off. A direct bit22 experiment enndled safely before another
handset test. See <workspace>/archiwum/sprzet/offmode-charge-20261102/loop-recovery for evidence.

This component controls entry into the already-insta
`talkman-offmode.rc` uses blocking init actions before `shutdown_done` (Android11
`system/core/init/reboot.cpp`):

- At post-fs-data, disarm the native charging entry flag for ordinary restarts.
- At shutdown, inspect the actual `sys.powerctl` request: arm for shutdown,
  disarm for reboot. Do not alter an unrecognized request.

`talkman_offmode.c` parses the existing FAT16 allocation and registry hierarchy
to locate the original global value. No hardcoded file cluster or value offset
is used. It requires this EFIESP geometry, an unmounted partition, matching FAT
copies, an allocated valid registry path, a clean/checksummed hive base block,
the expected binary value type and no unrelated BootFlow bits. A transition
changes one byte in one existing sector, flushes it and checks readback. It
never allocates a registry node or filesystem cluster on the phone. `--status`
only reads. `sys.talkman.offmode_policy` reports configuration state, not a
claim about physical charging.

Host builds with `-DHOST_TEST` accept explicit `--image FILE status|arm|disarm`
for offline verification. Real-image tests prove exactly one byte per
transition, byte-identical arm/disarm roundtrip and refusal of damaged hive
headers or divergent FAT copies without a write.

The earlier app-local BootFlow experiment did not select native charging on
this firmware. It was removed; the final helper uses the original global
value and needs no new BCD key. Do not install that abandoned app-local setup.

Runtime evidence and original EFI/kernel backups are under
`<workspace>/archiwum/sprzet/offmode-charge-20261102` relative to the project workspace. Physical
charger insertion, cable removal/reinsertion, ordinary power-button start and
normal reboot must be qualified on this handset; a successful isolated entry
does not prove all of them. Low-battery, thermal, PD and Qi behavior require
separate qualification. The current development ROM is SELinux permissive;
this stage does not establish enforcing-policy support.
