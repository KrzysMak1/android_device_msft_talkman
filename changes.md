# Changes

This file is a description of the tree. It is not a procedure.

Purpose, Progress, and differences compared to the community repository stay in [`README.md`](README.md).

### Glance timeout, settings page, battery (2026-12-29, installed on a phone)

- Glance switches off after 5 minutes, the default of the Windows settings page (30 s, 5 min, 15 min or always). It stays on while charging, as in Windows, and both can be changed.
- Settings > Display > Glance: on/off, timeout, always on while charging, night mode (red, green or blue, 22:00 to 7:00). A build with `TALKMAN_GLANCE=true` now sets `persist.sys.talkman.glance=1`.
- A full battery shows its level, for example "98% - Charged", and the level is refreshed every minute.
- NOT 1:1 with Windows: the separate Battery Saver timeout (30 s) and its place on the page; no "show background" option.
- Checked on the phone: switch-off with short timeouts and a simulated unplug, return on the charger, the battery text with simulated values, the page, the three night colours in screenshots. Not checked: five minutes with the cable really out, Battery Saver. Once, after the first restart, Glance showed the "Manage / Clear all" buttons instead of the clock; it did not happen again.

### Fixes after the first tests (2026-12-28, installed on a phone)

- The colour library writes the third order PCC term to the right registers.
- Sensor FIFO reads above 256 bytes; thermal manifest; the Glance overlay comes before the defaults.
- Android no longer waits at boot for the optional thermal HAL.
- `talkman-hill-setup.sh` reads the flash calibration once per boot. The driver refuses the read while the LED levels are set, and the part powers up with them set but unlit; the script overrides the refusal for exactly that state and one read.
- The kernel resets the touch controller after its supply was cut.

### Opt-in Windows functions (2026-12-27, installed, switches off, not tried)

The whole set was built and installed on one RM-1104. The phone boots, Wi-Fi, the front camera and 1080p
video work with every switch off. **The functions themselves were checked on the host only.** Restart after
changing a property. `R.` is `persist.vendor.camera.talkman.re16.`.

| Function | Switch |
|---|---|
| Windows brightness slider and automatic brightness | `persist.sys.talkman.win_brightness=1`, `persist.vendor.sensors.talkman.win_als=1` |
| 400 and 550 nits in sunlight | also `persist.sys.talkman.win_hbm=1` |
| Assertive Display in sunlight, saturation through PA | `persist.sys.talkman.win_sunlight=1`, `persist.sys.talkman.colour_pa=1` |
| Glance | build with `TALKMAN_GLANCE=true`; `mdss_dsi_panel.lp_mode_enable`, `persist.vendor.display.doze_suspend_enable`; see also the entry of 2026-12-29 |
| Shared memory for focus, exposure and white balance | `persist.camera.talkman.afshm=1`, `persist.vendor.camera.talkman.shm3a=1` |
| Focus retry and lens position | `persist.camera.talkman.afretry`, `.posturekeep`, `.cafexpnorm` |
| Frame board in memory, process priorities | `R.frameboard=1`, `R.camsched=1` |
| Front sharpening, tone index, faces, shading rhythm, focus motion | `R.frontcpp=2`, `R.toneidx=2`, `R.facetrack=1`, `R.lscsched=1`, `R.afmotion=1` |
| Flash in a photo | `R.flashphoto=1`. 50 mA only; the LEDs can overheat |
| Motion sensors, batching, idle sleep | `persist.vendor.sensors.talkman.motion`, `.motion_sig`, `.batch`, `.idle`. Without the Windows gesture algorithm (not included) no Windows gesture is recognised |
| Windows thermal limits | `persist.vendor.talkman.thermal_win=1`. **Do not leave it on**: it powers the phone off at 56 C board, 68 C eMMC or 90 C cpu2, and cpu2 reached 90 C at full load with today's limits |
| Temperature for Android | `persist.vendor.talkman.thermalhal=1` |
| Four microphones, Windows speaker processing | `persist.vendor.audio.talkman.quad_rec`, `.quad_raw`, `.spk_windows` |
| Stronger vibration brake | `persist.vendor.vibrator.talkman.safebrake` |

- USB host is declared to apps only with `TALKMAN_USB_HOST=true`; it was declared although the driver was off.
- The high brightness node is `fb0/talkman_hbm`. With the name `fb0/hbm` the LineageOS LiveDisplay HAL took it
  over, exited and the boot looped.
- This set needs the `lineage-19.1` kernel of the same day.

### Rear video frame rate, lost preview buffer (2026-12-24, installed on a phone)

- Rear 1080p video had about 18 frames per second. Cause: the colour filter (`re16.yboost`) and Clarity run on the CPU for every frame, and the video buffer is mapped uncached and was read byte by byte. The filter now moves 64-byte blocks (`talkman_blockread.h`), and Clarity reads the GPU result through pixel buffers. Measured on one RM-1104: 29.5 and 29.7 fps with one or two gaps of about 70 ms in 5 s; front camera 30.0 fps, no gap. The colour filter gives the same bytes as before; the Clarity preview can differ by 1 of 255 (rarely 2). The recorded file does not contain Clarity.
- Start of recording: sometimes the camera daemon keeps the last preview buffer when the requests stop. The framework then waits 5 s and reports "cannot start the camera". This was already seen on 13 December; with the faster filter it happened in 2 of 25 starts. **The cause in the daemon is not known.** The HAL now notices that nothing has moved for 1.5 s (longer for long exposures), returns the buffer as an error and restarts the streams (log: `RE16_RESCUE`). Test with a driver that loses one buffer on purpose: 4 of 4 recordings start, without the rescue 0 of 2. `persist.vendor.camera.talkman.re16.rescue=0` turns it off. NOT 1:1 with Windows.

### Video stabiliser (2026-12-24, switch off, never run)

- The Windows video stabiliser has never started: `liboemcamera.so` does not fill the list of stabilisation types, so the HAL sees `eisCap=0`. `re16.eiscap=1` (default 0, rear camera only) fills it in. Before it can be on by default it needs a test with a moving phone: direction of the gyroscope axes, frame edges, `WINEISWARP_APPLY` in the log.
- The log line `WINEIS_WARP ... status=invalid_timing` comes from an observer that only watches. An earlier version of this file named it as the cause; that was wrong.

### Cover picture of HDR and flash/no-flash shots (2026-12-23, installed on a phone 2026-12-24, switch off, effect not tested)

- `re16.cover`, default 0. After a successful FnF render the photo service also renders the first frame alone and saves a mix of the two, with the weights Windows uses for the visible picture (`1`: half and half; `2`: the first frame only, the Windows result when Rich Capture auto mode is supported). HDR with `2`: the first frame only (Windows does this when the sensor is flagged "high quality"). HDR with `1` is not mixed yet: Windows chooses by exposure statistics that are not measured here. Which value matches a Lumia 950 under Windows is not known. Not 1:1: the first frame is a separate single-frame render, not the reference output of the multi-frame pipeline. Costs one more render. Restart the service after turning it on.

### Touch metering region for the original AEC (2026-12-23, installed on a phone 2026-12-24, switch off, effect not tested)

`persist.vendor.camera.talkman.re16.touchae` (default 0). Works only with `persist.debug.lumia.face3a=0` (the default is 1): with it the app writes the face into the same field. The stock app already sends `AE_REGIONS` on a tap, but the native AEC core ignores that parameter (type 58), so the original Windows engine never saw it. With the property on, the bridge maps the rectangle to the statistics grid and the engine passes it to `0x48deb4` as a touch region (type 0), as the Windows driver does: it has priority over a face for exposure, and `0x48db90` releases it when the region goes away. White balance does not follow a touch (Windows offers no white balance region). Request protocol 3 appends the four grid edges; without a region the request is unchanged. A host test covers the mapping. Coordinate space and the parameter layout are read from the native libraries, not observed on a phone.

### ASF 9x9 filter of enlarged frames (2026-12-23, installed on a phone 2026-12-24, switch off, effect not tested)

- `re16.asfds` (default 0): when the frame is enlarged more than 1.43x in total (VFE and CPP, so digital zoom), the fifth ASF 9x9 filter is replaced by the one the Windows CPP packer uses. It only replaces a Windows tuned filter, so it needs `cppdyn=1` (or `cpp=1`), and the header `talkman_asf_ds_data.h` from the extraction; without either nothing changes. The log says `RE16_ASFDS`.

### CPP noise filter gain knots (2026-12-23, installed on a phone 2026-12-24, switch off, effect not tested)

- `re16.cppknots` (default 0): with `cppdyn=1` / `tnrwin=1`, the WNR and TNR rows are taken at 1, 3, 4, 6, 8 and 16x instead of 1, 2, 4, 8, 16 and 32x. Over 1..16x the largest difference of a filter word from the Windows code falls from about 100 % (at 6x) to about 12 %. Still NOT 1:1: the CPP interpolates its own table linearly. ASF is unchanged. Needs one more generated header, `talkman_cpp_n1_knots_data.h` (run the extraction again).

### Face region for photo colour, service side (2026-12-23, installed on a phone 2026-12-24, switch off, effect not tested)

- `re16.arcface`, default 0: the camera app can hand the box of one face to the photo service together with the RAW. ARC gets it under the same keys Windows writes for every still frame, and uses it as the white balance and exposure face region. The app sends it from the version that has the face hint.
- The persistent worker takes the box after its next build. An older worker refuses the job once and the photo is rendered without the face.
- The other renderers are built outside this tree; the ones shipped now ignore the box (the log says `sent=1`, not applied).
- NOT known: whether the colour of a real photo changes without the 3A windows path (`win_3a`). LLF night shots and DNG do not get the face.

### Flash/no-flash merge gets its exposure statistics (2026-12-23, installed on a phone 2026-12-24, switch off, effect not tested)

- `re16.fnfstats` (default 0): Icaros decides between the flash frame and the reference from `OPS.AEC.{NF,F}.{P97Index,P90Index,Average,LuxLevel}`; the port passed none, so it always merged. With `1` the rear camera's AEC worker reports the original analyzer's values, the daemon keeps the last sample without LED and the last sample in the pre-flash, and `talkman-icarosd` hands all eight to the FnF worker (`talkman_arc_fnf_input.inc`), only if both match the two raw frames. NOT 1:1: the pre-flash exposure is the native one; the LED settle/onset times are heuristics.
- It has no effect until the prebuilt GPU workers in `camera/windows_arc/rom/` are rebuilt with the new `.inc`. Without the rebuild only the measurement is logged (`RE16_FNF_STATS`, `RE16_ARC_FNF_STATS`).
- Host test: `sh camera/windows_aec/tests/run.sh`.

### Faces in the camera, step counter (2026-12-23, camera part installed on a phone 2026-12-24)

The camera part runs on one RM-1104 since 24 December 2026; the step counter does not. Checked there: photos and 1080p video with both cameras, no crash, and on the front camera the log line `RE16_ANTIBAND profile=1 mode=1` (50 Hz, no SIM). Not checked: whether stripes under a lamp are gone, and a photo with a detected face. In that dim room the exposure was 66 ms, above the range that is rounded. The rear camera was on the native AE in the log, so anti-banding was not seen there.

- Face metering (`re16.facemap`, **default 1**): the port did not call the Windows step that builds the face weight maps (0x494d84), so a frame with a bright detected face came out too bright. Now it is called in the Windows order, for both cameras. In the synthetic test a bright face is 0.5-1.8 EV darker than before, byte for byte as the Windows code. `0` = the earlier behaviour. It only matters when an app switches face detection on; the rear camera also needs `persist.camera.talkman.winrearface=1`.
- Face autofocus, rear camera (`re16.afface`, default 0): the detected face is the AF region while the user has not touched the screen. NOT 1:1: one face instead of a list, and the statistics window uses the port's rounding.
- Anti-banding (`persist.vendor.camera.talkman.re16.antiband`, **on by default**): the ported exposure code never asked for it (the frequency field was never set, and the port's ISO bound made the Windows code switch it off on every frame), so stripes under lamps are expected, mostly on the front camera indoors. Now the original solver rounds exposure times between one and four mains half periods (10-40 ms at 50 Hz, 8.3-33 ms at 60 Hz) to the grid; longer times stay as they are, as in that code. As in Windows (0x53a5a0), the country code of the network, or else of the SIM, selects 60 Hz for 50 listed countries and 50 Hz for all others. `50` / `60` = fixed, `0` = off. NOT 1:1: without a country code Windows reads its power line setting, the port takes 50 Hz; the app's anti-banding setting is not read. Emulator test only: `camera/windows_aec/tests/antiband_unicorn.py`.
- Not changed: with rear flash on AUTO the exposure still comes from the native AE. Its flash decision cannot be trusted while the Windows AE drives the sensor (see the comment in `aec_live.c`). NOT 1:1 with Windows.
- Rich Capture "On", engine side (`persist.vendor.camera.talkman.re16.richon`, default 0): the engine accepts Windows mode 10 and the camera service reports bit 9 (0x200) so the app may ask for it. Windows then takes HDR without the contrast test, or its low-light scene in the dark: there Windows fuses nothing, and the app takes a single photo. The extra long exposure Windows keeps is not saved (NOT 1:1). Emulator test only: `camera/windows_aec/tests/richon_unicorn.py`.
- Step counter (`persist.vendor.sensors.talkman.steps`, default off): counts in the motion sensor itself. NOT 1:1 with Windows, which counts in the audio DSP. Read `sensors/README.md` first: after a failed test the phone must be powered off completely.

### Small camera fixes from the review (2026-12-24, installed on a phone the same day)

- Autofocus: if the native port stops delivering statistics after a restore, the bridge gives up after 120 frame starts instead of waiting without end; it already did so when statistics came but did not match. An AF process whose engine reset failed exits and init starts a fresh one. A face rectangle is used only for the frame it was reported for.
- Exposure: a failed engine construction is reported until the stream ends, not repeated on every frame. White balance: a reset after an incomplete construction is refused, and applied gains from an earlier stream or exposure mode are not matched any more.
- Lens shading: a request with history is sent again only when it did not leave the process, so one frame cannot be counted twice.
- `re16.la40`: a repeated or older frame does not refresh the published tone. RAW: no noise profile is derived from an ISO of 0. HAL: a closed daemon socket gives an error instead of SIGPIPE.

### Screen colours, memory card start-up (2026-12-23, on the phone)

- Screen colours: `LumiaColourPipeline` / `LumiaColourMath` (patch `frameworks/base/0004`) and `colour/jni/` program the input LUT, the 11-term PCC polynomial and the output LUT as the Windows panel driver does, from the unit's own factory measurements (DPP) and the generic panel data in `lumia_colour_prior.bin`. Opt-in: `persist.sys.talkman.colour_win=1`. The maths was compared on a computer with the original driver run in an emulator.
- Settings has one page, Display > Screen colours, instead of two. All modes were switched on the phone and the state of the display blocks was read back. Not checked: a flash while switching, TalkBack, Settings search. The colours were not measured with an instrument.
- Known difference from Windows: the PA saturation of +1 (Vivid) and +2 (custom, saturation 100) is not applied yet.
- With a memory card used as internal storage, one or two apps crashed (SIGABRT) at every boot, because the mount point existed before the card was checked and prepared. Fixed in `system/vold` and in the zygote (patches `system/vold/0001`, `frameworks/base/0007`). **Both need the `fs/pnode.c` fixes of the kernel branch.**

### Camera RE16: ISP/CPP tuning, native modes, ARC worker, ZSL, AF, flash (2026-12-18..21)

- Source: the same offline method as above. Code comments name the rounds F4..F11, N1..N6, W1..W12 and L1. **Status:** W9..W12 and L1 have only passed offline tests (host tests and ARM emulation); they had not been flashed to the phone when this was written. Earlier rounds were only partly checked on one phone. Unless a line says otherwise every new switch is `persist.vendor.camera.talkman.re16.<name>`, **off by default**, and this tree does not turn it on. Where the code says it is a heuristic (not 1:1 with Windows), it is one.
- ISP / CPP tuning from Windows (`bpc44=2`, `abfoff`, `colorconv`, `demosaic`, `chromaoff`, `ltmwin`, `cppdyn`, `cpproles`, `tnrwin`, `la40frame`, `wbcap`): all nine rear and front ISP chromatix libraries are now built by one provider (`extract/vendor-tree/Android.mk`); six-gain ASF/WNR/TNR rows; CDS is forced off while CPP TNR is active.
- Sensor modes (`nativemodes=1|2|3`): the extended Windows IMX230 mode table (center-crop 2x and 1.5x, 120 fps) in `camera/sensors/imx230_long_exposure/`.
- Colour (`yboost`, `clarity`, `vibstep`, `vibcpu`, `satq8`): Icaros CPU chroma curve and preview clarity in HAL3.
- AF / AWB (`afzoom`, `afwinbf`, `afaedark`, `redeye`, `ois`, `flashawb`): AF windows under digital zoom, dark-scene CAF, red-eye pulses, OIS off switch, pre-flash AWB (rear AUTO, Hill flash only).
- ARC still (`arcworker`, `arcwin1to1`, `arcprewarm`, `arccache`, `arcfeedopt`, `arcpbo`, `arcreserve`, `arcrawlsc`, `arclscwb`, `arcframe3a`, `arcwinscale`, `arcbackground`, `arcjpegonce`, `halarczoom`, `rawfd`, `tempconnect`, `fastshot`, `shottime`, `ccistamp`): persistent GPU worker (`talkman-icaros-worker`), per-frame 3A/LSC inputs, shorter capture path, optional short CPU/GPU clock floor while it renders. The ARC daemon now runs in its own SELinux domain `talkman_arc`, and the camera app in `lumia_camera_app`, selected by the public certificate in `sepolicy/mac_permissions.xml`. An app signed with another key stays an ordinary app and cannot connect to the ARC service; use your own certificate there if you build the app yourself. The `ccistamp` input needs a matching kernel.
- ZSL (`zsl`, `zslapp`, `zsllagms`): RAW history ring and Windows frame selection in HAL3, with a low-memory guard.
- Hill 3-LED flash (L1): torch node permissions fixed. **The flash with the Windows profile still gives no light on the hardware; work is ongoing.**
- The worker is published as source only (`talkman_icaros_worker.c`, recipe in `camera/windows_arc/worker-build/`): its binary would contain shaders translated from `Icaros.dll`. Without `rom/talkman-icaros-worker` the build skips it.
- Windows data is still not stored here. Three more headers are generated from your own files by `extract/wingen.py` (needs `unicorn`): `talkman_cpp_n1_data.h`, `talkman_isp_demosaic_data.h`, `talkman_yboost_curve.h`.
- App: `apps/lumiacamera/AparatLumia.apk` is build 9668 (`1.56.2-lumia.52-re16-w12`) from the public sources: optional ZSL and fast photo, both off by default. No Microsoft resources inside; not yet tested on a phone in this form.

### Camera RE16 follow-up: ARC, front camera, colour, flash, DNG, JPEG (2026-12-12..18, tested on one phone)

- Source: the same offline decompilation as above (Windows camera drivers and `Icaros.dll`, read with Ghidra and replayed in an ARM emulator) plus phone tests of 2026-12-13, 12-17 and 12-18. Everything new is behind `persist.vendor.camera.talkman.re16.<name>` (default 0) unless a line says otherwise. Where a fix is a heuristic and not a copy of the Windows behaviour it says so. The internal stage names that remain in code comments (E1..E8, F1, F1b, F2, F3) refer to the rounds listed here.
- E1 ARC still (`arcstill`, `arclsc`, `arcwin3a`, `arcgain`, `archallsc`): the still taken through the original Windows ARC pipeline gets the Windows rear exposure/start state, the Camera2 lens-shading grid is handed to the original code (`talkman_arc_lsc_input.inc`, `talkman_arc_hal_lsc.*`), and the original 3A and LSC stage can be enabled for the render. `arcdirect` lets `talkman-icaros-direct-analyzer` write the single output frame straight into the caller's memfd instead of a file (`talkman_arc_direct_output.inc`); `arcdiag` adds timing logs.
- E2 front camera start (`frontstart`, `frontstill`, `frontcolor`, `frontasf`, `frontcpp`, `frontorient`, `winstartdrop`): Windows front AE/AWB start-up policy, front colour and LSC input for the ARC render (`frontcolor`), (`front_start.h`, `front_still.h`, `start_policy.h`, `startup_wb.h`), the Windows frame-drop count at start, optional 180 degree mount-angle test, front CPP ASF/WNR rows. Vendor tree: the front `ov5693` CPP libraries are now built by the same chromatix provider as the rear ones (`extract/vendor-tree/Android.mk`, `talkman-camera-xml.mk`).
- E3 AF / AWB / LSC / AEC (`afresume`, `videocropaf`, `awbface`, `aecawb`, `aecawbctl`, `aeclong`, `gainstatsdg`, `lsciir`, `rearstart`): `afresume` and `videocropaf` select the resume path and the centred crop window for video AF; AWB gets face boxes and the Windows control words from AEC (`aecawbctl`, `awb_protocol.h` v4); AEC long-exposure lines (`aeclong`) and sensor-DG statistics (`gainstatsdg`); LSC gain and lux pairing between the AWB and LSC workers (`lsc_live_pair.h`, `lsc_client.*`); shared MICOPT state (`micopt_share.h`).
- E4 speed / CPU (`camcpu`, `quietpreview`, `stillfast`, `videostart`): `qcamerasvr` runs in a private cpuset (`talkman-camera`, CPUs 0-2, widened to 0-2,4-5 while a stream is running when `camcpu=1`, via `vendor.camera.talkman.streaming`); `quietpreview` silences the per-frame diagnostics (`preview_diagnostics.h`); the ARC app flags tell the app which fast paths exist (`talkman_arc_protocol.h`).
- E5 colour (`la40`, `srgb`, `vibrance`, `ltmhw`, `toneidx`, `bpc44`, `gammaev`): Windows LA40 ContrastLUTY from the original MICOPT step, WB40 + CC40 (sRGB matrix) packing and the native CC40 offset words kept (`windows_srgb_offsets.h`: the sRGB block no longer lifts the black level), skin/vibrance SCE40 block, LTM44 hardware block, tone index, BPC44/BCC44 thresholds from the Windows Chromatix (`talkman_ltm_chromatix.c`), gamma exposure-compensation step. The snapshots are exchanged between the colour, gamma, AEC and LSC libraries through small ABI structs (`isp_re16_ioctl.h`, `windows_*_snapshot.h`). Heuristic (not 1:1): the offsets and the pedestal handling.
- E5 DNG (`dngwin`, `dngregs`, `dngfront`): the DNG header can carry the Windows black level, noise model and neutral point of the very RAW16 frame (`talkman_dng_win.h`, `talkman_dng_meta.h`, `sensor_ack/dng_frame.h`), and the front camera can write DNG (`talkman_front_dng.h`). The noise coefficients are the ten integers of the Windows CMCD basic RAW model; the gains are an ISO based estimate, not a register acknowledgement.
- E6/E7 Hill 3-LED flash (`hillflash`, `hillapply`, `torchlevel`, `flashauto`, `flashauto_thr`, `flashpre`, `flashwb`): opt-in and only with the variant kernel (`TALKMAN_HILL_FLASH=true` for the build). New library `camera/sensors/hill_flash` (`libflash_hill`, written from scratch; the register values come from the GPL-2.0 kernel device tree of hraj9258, see CREDITS.md) and `talkman-hill-setup.sh`, which copies the properties into the kernel module parameters. The HAL adds the Windows AUTO rule, the pre-flash frame limit (`qccamcore 0x64469c`) and the ambient colour mix for the lamp (`talkman_flash_logic.h`, `QCameraTorch`). Not 1:1 with Windows: the lux index estimate and the safe level tables. The per-unit flash table is generated from the phone's own NVM and is not part of this repository. Torch level node `ueventd` rule added.
- E8 hardware JPEG (`hwjpeg`): the ARC render can be encoded by the hardware JPEG engine in a short-lived helper (`talkman-hwjpeg`, `talkman_hwjpeg*.{c,h}`, ARC protocol v8) that shares the engine lock with the camera HAL (`mm_jpeg.c`, `QCamera3PostProc.cpp`). sepolicy for the helper and for the app's memfds (`camera.te`).
- EIS (`eis`): video EIS parity helpers (virtual margin 0.025, frame rate from the real period, held homography accepted) in `talkman_wineis_clark.c`.
- F1 / F1b / F2 / F3: scene fixes of 2026-12-17/18. F1: CC40 offsets and the turquoise preview of the rear camera; F1b: green-turquoise front JPEG (front Analyzer input; new prebuilt `rom/talkman-icaros-direct-analyzer`, the same GPU harness as the other `rom/` binaries); F2: AWB control from AEC (`aecawbctl`), front-face AE/AWB protocol v4, ROI map on by default in `winmodes.c` (was off); F3: DNG and per-stage timing of the ARC worker. Also `camifpad` (front CAMIF line padding kernel parameter, init rc) and a `cameraserver` to `camera` datagram permission for the same-frame LSC metadata.
- Not published, by design: the Windows tables (`ducati_dcc_tables.h`, `windows_base_gamma_data.h`, `tone_axis.h`, `windows_ltm_luts.h`, `pdaf_dcc_regs.h`, `talkman_cpp_re16_data.h`, the two `.lcm` files) are still generated by `extract/` from your own files; their hashes in `extract/sha256-manifest.txt` are unchanged. The per-phone calibration (`stock-af-calibration.json`, NVM dumps, `camera/reference/`) stays out as before.
- App: `apps/lumiacamera/AparatLumia.apk` is now the build from the public sources (version `1.56.2-lumia.46-re16-e8b`). It contains no Microsoft resources; the fonts, sounds and icons are read from `/vendor/etc/lumiacamera/` (filled by `extract/`).

### Rear camera RE16: AF, PDAF, AEC, LTM, CPP (2026-12-11..12, tested on one phone)

- Source: offline decompilation of the Windows 10 Mobile camera drivers (Ghidra) and phone tests of 2026-12-12. Everything new is behind a property; the defaults keep the 2026-12-11 behaviour except the obvious bug fixes listed here.
- AF posture: the accelerometer axes are negated to the Windows gravity convention (the Z sign was 180 degrees off, so the lens sagged the wrong way when pointing up).
- CAF: `cafrgb=1` (on in `system.prop`/`vendor.prop`) feeds the filled RGB planes to the original search; `controls` follow the real run mode (`af_caf_controls.h`); `afreadout`, `afrestorewait` and `afroifallback` fix CAF after a still capture, after video and after a rejected tap; `cafsweep*` is an opt-in coarse sweep when the focus value is flat (`af_flat_guard.h`); `cafbusy`, `lenslink`.
- PDAF: window offsets for the WIDE/FULL layouts, orientation (`pdaforient`), confidence and window props (`pdafconf`, `pdafwin`), optional IMX230 PDAF registers from the Windows DCC (`pdafdccregs`, `pdafnoclarkregs`; values generated by `extract/wintables.py` into `pdaf_dcc_regs.h`), native ROI map shared with the AF daemon (`afroimap`). PDAF only moves the lens with the actuator VAF supply of the kernel compat DTB (kernel `lineage-19.1` branch, 2026-12-12).
- AEC: gain statistics accept sensor digital gain above 1x and use a watchdog (`wingainstatswd`); ISP DG cap per viewfinder mode; Run3A glue switch (`run3aglue`); rear face AE ROI (`winrearface`).
- Gamma/LTM: descriptor byte passed to the original gamma engine; all six LTM banks (`re16.ltm`, needs a hooked `libmmcamera_isp_ltm44.so` that is not part of this tree); AWB with the Windows control inputs (`re16.awb`); LSC with the real lux of the completed AWB result instead of -1 (`re16.lsclux`).
- CPP: Windows six-region ASF 9x9 and WNR rows for the ordinary rear profiles (`persist.vendor.camera.talkman.re16.cpp=1`, default 0; data generated by `extract/wintables.py` into `vendor/msft/talkman/talkman_cpp_re16_data.h`).
- HAL3: `halarcrawguard=1` removes the 1.5 s wait for RAW after an ARC capture.

### Modem / radio after ONLINE (2026-09-15, measured, no camp)

- Two-step LK2ND: leftover=n stock `18D1:D00D`. First ram is the warm image (`oem talkman-warm`) with PT_LOAD **18** / AUTH **0x058DAE67**. Then a stay-class `boot.img`. Never leftover re-ram. Never flash reserved-memory. Boot-only. Not EDL.
- Proven on this telephone: MPSS S3 **ONLINE**. `SET_UICC` after `CARDSTATE_PRESENT`. persist `dsds` then `ss` plus `ril-daemon` restart. Helper `setRadioPower` can get DMS GET mode **0** / SET ONLINE. SIM **LOADED** and `gsm.sim.operator.numeric=50502`. SST can leave `POWER_OFF` for `OUT_OF_SERVICE`.
- Vendor HIDL (`hardware/ril/libril/ril_service.cpp`): remap unlocked PERSO→READY so `GET_IMSI` can run; cookie-matched IRadio client death so helper `setResponseFunctions(null)` cannot clear a later Phone bind.
- Userspace in this tree: `talkman-rild-wait.sh` waits for HLOS ONLINE, runs two-phase `dsds`→`ss`, stops the phase-1 rild before starting Phone so stock RILJ `getService("slot1", true)` waits for the ss IRadio, and after bind + GET 0 issues one KEYCODE_WAKEUP so Phone SCREEN_STATE can re-queue NAS consider while `is_online=1`. Scores NAS **0x67** / `is_online` / `FORCE_NW_SEARCH` into kmsg. Does not send 0x67. `rild.legacy.rc` keeps `ril-daemon` disabled until that wait. qcril.db is a oneshot recover (not copy-every-boot). `persist.radio.force_nw_search=1`.
- Not proven: `mVoiceRegState=0` (`IN_SERVICE`). Do not mark a network Working. RSSI **99** is an empty QMI cache.
- Open hole: after the `ss` rild restart, Phone often does not call `setResponseFunctions`. `ITelephony.setRadioPower` (transaction 18) can return true anyway. The post-GET0 SCREEN_STATE keyevent is not proven on the telephone.

### Modem / MBA (2026-09-06, measured, MPSS not ONLINE)

- Product is RM-1104 / 4VM_08r / MSM8992. Flash is boot-only on LK2ND `18D1:D00D`. Do not publish the Microsoft service schematic.
- Stay-up `#26` (`out/qa-m26-live-20260906.txt`, `boot_completed=1`, ~20 min): MBA **DEBUG 7**, hash paddr **0x0CC00334** (packed+0x334, unaligned vs `p_align` 0x1000), `RMB_MBA_STATUS` **-3**, metadata mapped at **0x0CC00000** (mdt 11304 packed 8028 mapped 16384), `SHARE_MEMORY` rc **-22**. `subsys3` modem **OFFLINE**. Venus OFFLINE; AR6320 and ADSP ONLINE. `ril-daemon` running after `libaudioclient_shim`.
- Lab **m35** ram-boot `#67` (`out/qa-m19-mba.txt`): `lab_identity=0`, win_hash kept PH01 `p_paddr=0x0CA00000`, `align_ok=1`, reloc **07000000 → 07400000**, MBA **STATUS=1 DEBUG=0** (MBA ready, pre-META). Preload segments 3–6; slice ended at seg 6 `0x075c0000`. No “ringing META” / “after META poll”. Kernel dies at about 7 s. MPSS still OFFLINE.
- Lab **m36** sent `pil_msa.lab_load_before_auth=0` (META before the hive preload). After-META STATUS/DEBUG was not captured (`adb` / `logd`). Do not claim META=3.
- Lab **m38** kernel `#70` (`pr_emerg` after-META): 4ee7 at about 8 s, `adb` authorizing, no shell. After-META not captured. MPSS ONLINE not claimed.
- `modem.mdt` on this tree is 11304 bytes, 24 PHDRs, hash PH01 `p_paddr=0x0CA00000` filesz `0x1c28`. Windows AUTH filesz sum is `0x02BD3367`. That is a file read, not a network pass.
- Do not bind `lc898212xd`. Rear camera IMX230 preview/stills stay as in Progress. AF at write **0x7c** is still not a lens move.

### X-phone QS line-art icons (2026-09-06)

- Shade tiles were still stock filled Material. SystemUI tints `com.android.internal.R.drawable.ic_qs_*` and `ic_wifi_signal_*`, plus a few SystemUI-local names (`ic_hotspot`, `ic_swap_vert`, `ic_qs_wifi_*`).
- Hairline stroke + empty middle, same language as the desktop pack. Tile wells use framework `config_qsTileStrokeWidth*` (the SystemUI copy of that name does nothing).
- Live RROs: `com.talkman.overlay.xphone.notif` v5 (android), `com.talkman.overlay.xphone.qs` v5 (SystemUI). Not marked Working until a shade screenshot in `out/qa-*`.

### X-phone boot CA pulse (2026-09-05)

- `gen-doom-melt.py` part1 was 24 identical white frames (`c 0 0`), so the mark sat still.
- part1 is now a 60-frame pulse: RGB split, scanline tears, fringe streaks, brightness 0.74–1.0. Interruptible (`p 0 0`) so the Doom melt still runs after boot-complete.
- Fade-in also ramps CA. Zip on the telephone: `/system/media/bootanimation.zip`. Next reboot shows it. Previews: `out/qa-bootanim-ca-20260905/`.


### X-phone lock screen overlay (2026-09-05)

- New late overlay `overlay-xphone` (PRODUCT_PACKAGE_OVERLAYS). Does not edit `overlay/`.
- SystemUI: Roboto Thin lock clock, tracked all-caps date (`EEEddMMM`), `SWIPE UP` hint, no lock glyph, no camera/phone shortcuts.
- Needs a SystemUI rebuild to show on the telephone. Not marked Working until `out/qa-*` lock screenshot.

- Live path is RRO `TalkmanXPhoneLockOverlay` (`com.talkman.overlay.xphone.lock`), not a SystemUI.apk replace. Enabled on this telephone 2026-09-05: date all-caps, padlock gone. Screenshot `out/qa-xphone-lock-20260905/lock-rro.png`.



### Front camera ident (2026-09-02, measured, not in HAL)

- Logs: `out/qa-cam-20260902/` (`FRONT-SENSOR-ID.md`, `front-smia-regs.txt`, `front-hm5040-check.txt`). Scanner holds L17 + MCLK2 and releases `CAM_FRONT_RES_N` GPIO **104**.
- CCI **master 0**, 7-bit `0x10`, write **0x20**. Scan: `model=0x2140 chip=0x03bb`.
- SMIA module: `MODEL_ID` **0x2140**, `MANUFACTURER_ID` **0x0A**, SMIA 1.0. That is Nokia/Microsoft **Ducati** (DCC `0A214000` / `0A214001`). It is **not** Sony IMX214 (`SENSOR_MODEL_ID` would be `0x0214`).
- Die: `SENSOR_MODEL_ID` **0x03BB**, sensor manufacturer `0x0019` = `0x01`, native array **2600×1952** RAW10 CSI-2. Public Linux CCS tables have no `0x03BB`. MediaTek `HM5040_SENSOR_ID` is `0x03BB` at Himax `0x2016`; on this telephone `0x2016` reads **0x0000**. HM5040 is **not** confirmed. Do not name a part in DT or XML.
- No CameraId 1. No front `qcom,slave-id`. Do not bind `libmmcamera_ov5693` or IMX214 as front.

### Rear AF / OIS (2026-09-03, lab)

- Companion on CCI1 write **0x7c** is Mitsumi **BU24210**. Rear module NVM / SMIA header: model `0xEACA`, manufacturer `0x0A`, rev major **5** → DCC **10454105** → firmware `bu24210_dl_ds1_8x1_rev17_2_Trial_Mitsumi_ST-Karma.kar`.
- Windows ARM32 `qccamrearsensor_primarySMIApp8992.sys` protocol (static): DTI pages through `0x0581` / `0x0583` / `0x0584` (64-byte max), then OIS_INIT at `0x0550`. AF position is a later write after firmware. Report: `out/qa-ois-re/BU24210-PROTOCOL.md`.
- On the telephone: DTI page writes ACK. `0x0524` stays `0x01`. First `0x0550` write NAKs and the chip leaves the bus. Same on rev11 / bu24214 / Mersu rev52. SMIA AF descriptor `0x1B04` / `0x1B40` is empty cold (`focus-mode: fixed` until a real 0x7c driver exists).
- Do not bind `libactuator_lc898212xd`. No `libmmcamera_ois_bu24210.so`. No `CONFIG_MSM_OIS`. Kernel `talkman-cci-scan` `ois` / `i2c` / `power` commands are the lab path.

### Photo strobe (Git `d3597bc`, not in the 2026-09-01 zip)

- HAL1 still capture can light `led:flash_torch` (GPIO 12) around `take_picture`, wait for AEC, then off. Modes `off,auto,on,torch`. `led:torch_0` is never written. Live snapshot during video does not strobe. EXIF Flash still says not fired.
- Quick Settings torch path is unchanged (`1fc5b8a`).

### GPU / touch (2026-09-02, measured `out/qa-gpu-touch-20260902-1749/`)

- Panel is 60 Hz TE (16.67 ms). Touch report ~113 Hz. Do not invent 90/120 Hz.
- `powerhint.xml` + `init.talkman.power.sh`: GPU wake/floor **300 MHz**, A57 input boost **1248 MHz** for 1.5 s, `sched_boost_on_input`. SurfaceFlinger `debug.sf.*.sf.duration=5.5 ms`, app **15.5 ms**.
- Synaptics S3708 F01 report-rate bit is ignored by firmware.

### Bluetooth media (2026-09-05, measured)

- Pairing uses QCA6174 Rome. Media stayed on the TAS.
- Cause: `/vendor/etc/audio_policy_configuration.xml` includes `a2dp_audio_policy_configuration.xml` by relative path, so it is looked up in `/vendor/etc`. The zip put that file only in `/system/etc`. `AudioFlinger` loaded primary, usb and r_submix, never a2dp.
- Fix: `device.mk` copies `a2dp_`, `r_submix_`, `usb_audio_policy_configuration.xml` and `default_volume_tables.xml` to `$(TARGET_COPY_OUT_VENDOR)/etc` as well. Pushed by ADB on 2026-09-05: `loadHwModule() Loaded a2dp audio interface`, ports `BT A2DP Out / Headphones / Speaker`. Owner confirmed media plays on the Bluetooth device.
- The earlier note that Android 11 needs `audio.bluetooth.default` was a tree read without ADB and is withdrawn; `audio.a2dp.default` is what this HAL loads.
- `persist.vendor.bt.a2dp_offload_cap` still claims DSP offload the MSM8992 HAL does not have; unchanged.

### Audio (2026-09-05)

HAL is AOSP `hardware/qcom/audio/hal` (`msm8974` platform code, `PLATFORM_MSM8994`), kernel machine driver `sound/soc/msm/msm8994.c`, codec WCD9330 `msm8994-tomtom-snd-card`. Every item below was read in that source and checked on the telephone over ADB (HAL restart, `logcat`, `dmesg`, debugfs). Nothing here is a full build or a flash.

- **Headphone routing (fixed, `audio/mixer_paths.xml`, `audio/audio_platform_info.xml`).** The bullhead files put headphones on `SLIMBUS_5_RX` / `AIF3_PB` / `RX3`,`RX4`. The mmo kernel has no `SLIMBUS_5_RX` or `SLIMBUS_6_RX` back-end DAI link and no `SLIM_5_RX Channels`; `audio_route` logged `Control 'SLIMBUS_5_RX Audio Mixer MultiMedia1' doesn't exist`, the same for `SLIM_5_RX_Voice Mixer *`, `SLIM_5_RX Channels`, `HPHR DAC Switch`, enum `SLIM_5_RX` for `AUDIO_REF_EC_UL1 MUX`. So HPHL/HPHR never received PCM. Now headphones, line and TTY use `SLIMBUS_0_RX` / `AIF1_PB` / `RX1`,`RX2` (`SLIM_0_RX Channels` Two), the same as the CAF msm8994 reference and as the HAL's own `hw_interface_table[SND_DEVICE_OUT_HEADPHONES] = "SLIMBUS_0_RX"`. The `backend="headphones"` tags are removed: that tag selects `HEADPHONE_BACKEND`, whose mixer controls are hard-coded `SLIM_6_RX Format` / `SLIM_6_RX SampleRate` (`platform.c` `platform_backend_config_init`) and do not exist here; untagged devices use `DEFAULT_CODEC_BACKEND` = `SLIM_0_RX Format` / `SLIM_0_RX SampleRate`, which the kernel has. Speaker combos keep `speaker-and-headphones` so both `QUAT_MI2S_RX` and `SLIMBUS_0_RX` get the MultiMedia mixers. Pushed to `/vendor/etc` and HAL restarted: none of the headphone controls is reported missing any more; after the next boot `speaker` / `low-latency-playback speaker` applied and a 48 kHz WAV played on the loudspeaker. **Audible headphone test is pending**: no headset was present.
- **Hi-res headphones (not added).** The HAL can set 24-bit and 96/192 kHz only on `HEADPHONE_BACKEND` (`headset_is_config_supported`, `platform_set_backend_cfg` → `S24_LE`/`S24_3LE`, `KHZ_96`, `KHZ_192`), and only through the `SLIM_6_RX` controls. For `DEFAULT_CODEC_BACKEND` the HAL forces `CODEC_BACKEND_DEFAULT_BIT_WIDTH` (16) and 48 kHz (`platform_check_playback_backend_cfg`, `default:` branch). The kernel does expose `SLIM_0_RX Format` (`S16_LE`,`S24_LE`,`S24_3LE`) and `SLIM_0_RX SampleRate` (`KHZ_48`,`KHZ_96`,`KHZ_192`) with `msm_slim_0_rx_be_hw_params_fixup`, so the ADSP/codec side can do it; the HAL does not drive it. `check_input_parameters` also stops at 96000. No 24-bit or 96/192 kHz profile was added to `audio_policy_configuration.xml`; the HAL would refuse or resample it. What it takes: either a `SLIMBUS_6_RX` back end + `SLIM_6_RX Format`/`SampleRate` controls in `msm8994.c` (bullhead layout), or a HAL change that lets the default codec backend follow the stream. Both are code, not XML.
- **Compress offload (nothing added).** `audio_hw.c` `is_supported_format` accepts `AUDIO_FORMAT_MP3`, `AAC_LC`, `AAC_HE_V1`, `AAC_HE_V2`; `get_snd_codec_id` maps only `SND_AUDIOCODEC_MP3` / `SND_AUDIOCODEC_AAC`. No FLAC, ALAC, APE, Vorbis or WMA. `audio_policy_configuration.xml` already lists exactly those four; a FLAC profile would make AudioPolicy pick offload and the HAL return `-EINVAL`.
- **AudioFX (already in).** `vendor/lineage/config/common_mobile.mk` adds `AudioFX`; `lineage_talkman.mk` inherits `common_full_phone.mk`. On the telephone `pm list packages` shows `org.lineageos.audiofx`. `dumpsys media.audio_flinger` lists `bundle` (NXP Equalizer / Virtualizer / Dynamic Bass Boost / Volume), `reverb`, `proxy`, `offload_bundle` (`libqcompostprocbundle.so`), `visualizer_hw`, `loudness_enhancer`, `dynamics_processing`, `volume_listener`, `qcom_pre_processing` (Fluence AEC / NS). The `audio_effects.xml` offload UUIDs `2c4a8c24…`, `509a4498…`, `a0dac280…`, reverb `79a18026…`/`eb64ea04…`/`6987be09…`/`aa2bebf6…` match `hardware/qcom/audio/post_proc/*.c`. No change needed.
- **ANC headset (not possible with this HAL).** `hal/msm8974/platform.h` has no `SND_DEVICE_OUT_ANC_HEADSET`, `ANC_HANDSET` or `ANC_FB_HEADSET`; the `anc-handset`, `anc-headphones`, `voice-anc-*` paths already in `mixer_paths.xml` are never applied. The codec exposes `ANC Function`, `ANC Slot`, `ANC1 MUX`, `ANC1 FB MUX` and DAPM `ANC HPHL`/`ANC HPHR`, so the codec side exists. ANC also needs `acdb_loader_send_anc_cal` from the ACDB, which fails today (next item). No test possible; not claimed.
- **ACDB does not load (root cause found, not fixed).** `persist.audio.calfile0..7` in `system.prop` name `*_cal_8994.acdb` and `Codec_cal_8994.acdb`; `talkman-vendor.mk` ships `/system/etc/acdbdata/{Bluetooth,General,Global,Handset,Hdmi,Headset,Speaker}_cal.acdb` (bullhead import). So `acdb_loader_init_v2` returns `-1` before reading a file and the HAL logs `ACDB initialization failed`, `Error reading MBHC general config`, `Error: ACDB ANC returned = -1`. Every route runs without ADM/AFE calibration. Setting the real names on the telephone (props only, reverted) got further: the loader reached `AUDIO_ALLOCATE_CALIBRATION` on `/dev/msm_audio_cal` and the kernel answered `audio_cal_shared_ioctl: cal type size 16 is Invalid! Max is 0!`. Reason: bullhead's `libacdbloader.so` / `libaudcal.so` follow the bullhead `msm_audio_calibration.h`, which inserts `AFE_TOPOLOGY_CAL_TYPE`, `AFE_CUST_TOPOLOGY_CAL_TYPE`, `LSM_CUST_TOPOLOGY_CAL_TYPE`, `LSM_TOPOLOGY_CAL_TYPE` after `AFE_SIDETONE_CAL_TYPE`; the mmo kernel enum does not have them, so cal type 24 lands on `ADM_RTAC_INFO_CAL_TYPE` (size 0). With the loader half-initialised, the first `out_write` → `platform_send_gain_dep_cal` → `acdb_loader_send_gain_dep_cal` → `libaudcal GetMidPidCalibTable` dereferenced NULL and `android.hardware.audio.service` crash-looped (no sound at all). **Do not change the calfile names** until the kernel `include/uapi/linux/msm_audio_calibration.h` + `audio_cal_utils.c` (+ `q6afe.c`/`q6lsm.c` topology handlers) carry the bullhead cal-type order, or a `libacdbloader` built for the mmo ABI replaces the blob. Then ANC, gain-dependent cal and MBHC-from-ACDB become possible.
- **Loudspeaker + earpiece together (not possible in XML).** `platform.h` has `SND_DEVICE_OUT_SPEAKER_AND_HEADPHONES`, `_AND_LINE`, `_AND_HDMI`, `_AND_BT_A2DP`, `_AND_BT_SCO(_WB)`, `_AND_USB_HEADSET`; there is no speaker-and-handset device and AudioPolicy never asks for `SPEAKER|EARPIECE`. Doing it needs: a new `SND_DEVICE_OUT_SPEAKER_AND_HANDSET` in `platform.h` / `device_table` / `acdb_device_table` / `backend_tag_table`, a `platform_can_split_snd_device` entry, a selection rule in `platform_get_output_snd_device` (there is no `audio_devices_t` for it, so it would have to be a policy or a custom key-value), mixer paths `speaker-and-handset` and `<usecase> speaker-and-handset` (QUAT_MI2S_RX + SLIMBUS_0_RX with `RX1 → EAR`), and a policy `devicePort` if a real device type is chosen. Not done; no mixer path hacks.
- **Headset detection (kernel side, measured, no plug test).** `/dev/input`: `msm8994-tomtom-snd-card Headset Jack` (SW 0x02 headphone, 0x04 microphone, 0x06 line-out, 0x0e–0x11 unsupported/physical insert) and `msm8994-tomtom-snd-card Button Jack` (KEY 0x72/0x73/0xe2/0x104–0x107/0x246). `/sys/kernel/debug/wcd9xxx_mbhc`: `micb_mv = 2700mv`, `v_ins_hu = 2399mv`, `v_ins_h = 2398mv`, `v_b1_hu = 789mv`, `v_b1_h = 738mv` (thresholds computed, detection armed). MBHC runs on `def_codec_mbhc_cal()` from `msm8994.c` because the HAL's `wcdcal_hwdep` write is empty (`incorrect firmware size 0 for mbhc`, ACDB item above). DT 4-pole jack, inverted insert. A headset plug test by the owner is still needed.
- **Left as found (loudspeaker agent's area):** `AUDIO_REF_EC_UL1 MUX` has no `QUAT_MI2S_RX` value in this kernel (`ec_ref_rx` = `SLIM_RX`, `I2S_RX`, `PRI/SEC/TERT/QUAT_MI2S_TX`, `SEC_I2S_RX`, `PROXY_RX`), so `echo-reference speaker` does nothing; `RX4 DSM MUX` / `RX6 DSM MUX` and the `MultiMedia* Mixer MI2S_TX` capture controls do not exist either.

### RIL (2026-09-02, measured, shim not in the zip)

- `ril-daemon` restarts: `dlopen failed: cannot locate symbol AudioSystem::setErrorCallback` from `libril-qc-qmi-1.so`. MPSS stays OFFLINE because rild never votes `subsystem_get("modem")`. GPS 0 satellites follows.
- Bullhead-style `libaudioclient_shim` maps `setErrorCallback` → `addErrorCallback`. Needs a **system** image (linker64 `TARGET_LD_SHIM_LIBS`). Boot-only cannot prove it.

### Kernel boot-only items (2026-09-02, kernel `2b59cf6d3f6`, not yet on the telephone)

These live in `android_kernel_mmo_msm8994` and need only a `boot.img` flash. None is measured yet.

- Modem: stock `msm8992.dtsi` marks the APPS↔MODEM SMD edge `qcom,not-loadable`. Then `smd_edge_to_pil_str()` is NULL and nothing in the kernel calls `subsystem_get("modem")`; only the QMI peripheral-manager vote from `rild` boots MSS. `common/talkman-modem.dtsi` deletes that flag, so the first `smd_pkt` open (qmuxd on `DATA5_CNTL`, retried every second) runs `pil_boot("modem")`. `firmware_class.c` `fw_path` has `/firmware/image` (the GPT modem partition from `fstab.talkman`), where `mba.b00`, `mba.mbn`, `modem.mdt` are. The IPC-router XPRT keeps `qcom,disable-pil-loading`: it probes before `/firmware` is mounted and does not retry. Success is `pil-q6v5-mss` / `subsys-restart: modem ONLINE` in `dmesg` and GPS `numSvs` > 0. A TZ reject shows as `pil-q6v5-mss ... error` on the same boot.
- Qi: PM8994 GPIO **2** (`WLC_EN`) and GPIO **14** (`WLC_DET`) are digital inputs, no pull. The receiver `EN` polarity is not on the drawing and the telephone Qi-charges with the AP off, so `WLC_EN` stays at the receiver default. Read `/sys/kernel/debug/qpnp_pin/pm8994-gpio/2` and `14` and `power_supply/dc/present` on a pad before any output is driven.
- USB-C `common/usbc.dtsi` (PMI8994 GPIO 5 VBUS switch, GPIO 8/9/10 HD3SS460) is committed; `msm8992-chi.dtsi` at HEAD already included it. No PD.
- Camera pinctrl `cam_sensor_front_rst_*` (GPIO 104) and `cam_sensor_iris_*` (GPIO 102), LVS1 always-on, L25 init 1.15 V, torch label `led:flash_torch`, TAS2552 PGA 11 dB are committed (were working-tree only).
- `talkman-cci-scan`: the front sweep now releases `CAM_FRONT_RES_N` (GPIO 104) after L17 + MCLK2. A sensor in reset never ACKs; that is why the front half of every scan was empty. New debugfs `power` (`rear` / `front` / `off`, holds rails + MCLK + CCI INIT) and `i2c` (`r|w <master> <sid7> <reg> [val] [alen] [dlen]`). This is the tool for the BU24210 at write `0x7c` (sid `0x3e`, L23 VAF on): the `.kar` header byte 4 is `0x7c`, and Rohm publishes no BU24210 register map, so a lens move needs a register found on the telephone, not a guessed one. No `qcom,actuator` node: CAF `msm_actuator` takes the slave address from the userspace actuator library, so a node without `ActuatorName` does nothing. No `lc898212xd`, no `CONFIG_MSM_OIS`.
- `cpu-boost`: on `mmo,talkman` the kernel defaults are `input_boost_ms` 1500, `input_boost_freq` 0-3:960000 4-5:1248000, `sched_boost_on_input`. Same values as `init.talkman.power.sh` / `powerhint.xml`. KGSL `qcom,initial-pwrlevel` was already 4 (300 MHz).
- Touch: the `synaptics,rmi4` driver never writes F01 `report_rate`; the panel firmware default stands. No kernel register raises it. Measure with `getevent -t` before changing anything.

### Quick Settings flashlight (2026-09-02)

- Measured on the telephone (`out/qa-torch-20260902/`): the tile said **Camera in use** with no camera client. `dumpsys media.camera` said `Has a flash unit: false`. SystemUI `FlashlightControllerImpl` had `mCameraId=null`, `mTorchAvailable=false`. The tile shows that string whenever `mTorchAvailable` is false; it never reached `setTorchMode`. There was no `CAMERA_IN_USE` and no held device.
- Cause: mm-camera has no flash driver for this board (no `FlashName`, no sky81296, `flash subdev id = -1`, `led flash is not supported for this sensor`). HAL1 then set no `flash-mode-values`, so cameraserver `DeviceInfo1` saw no torch and `FLASH_INFO_AVAILABLE` was false. The module was API 2.3 with `set_torch_mode = NULL`.
- Fix in `camera/QCamera2`: `util/QCameraTorch.cpp` writes **only** `/sys/class/leds/led:flash_torch/brightness` (0 or `max_brightness`). The module is API **2.4** with `QCamera2Factory::set_torch_mode`. It returns `-EBUSY` while a device is open and sends `torch_mode_status_change`. `open()` turns the LED off and sends `NOT_AVAILABLE`; `close()` sends `AVAILABLE_OFF`. `getCameraInfo` sets `resource_cost` 100 (API 2.4 makes it HAL-owned).
- HAL1 parameters: when the backend has 0 flash modes and the LED node exists, `flash-mode-values` is `off,torch` and `updateFlash` drives the LED. `CAM_INTF_PARM_LED_MODE` is never sent to the daemon in that mode, so preview and ZSL are unchanged.
- Result: tile ON → `led:flash_torch` 255, `torch_0` 0, `Device 0 is closed`. Tile OFF → 0. Snap open → LED 0 and tile **Camera in use** (correct). Snap close → tile available. Snap preview frames present at 30 fps before and after (SurfaceFlinger latency). `screencap` shows the MDP YUV overlay as black with the old HAL too; it is not a regression.
- `liblight/lights.c` `LIGHT_ID_FLASHLIGHT` also writes only `led:flash_torch`. `led:torch_0` is the red indicator.
- Owner confirmed 2026-09-02: Quick Settings flashlight works. Keep `1fc5b8a`.
- `cmd statusbar click-tile` / `remove-tile` crash SystemUI (`CustomTile.toSpec` NPE, a custom tile with a null component in the tile list). Not fixed here. Use `input tap`.

### Install and first boot (2026-09-02)

- Procedure: [`docs/INSTALL.md`](docs/INSTALL.md). Pages: https://archienz.github.io/android_device_msft_talkman/INSTALL.html. How to update Pages is in that file.
- `manifest.xml` does not list health 2.1, power 1.0, or vibrator 1.0. Those HALs ship `vintf_fragments`. A duplicate list made `hwservicemanager` reject the device manifest (`HAL vibrator has a conflict`). SurfaceFlinger then aborted `gralloc-mapper is missing` (black screen).
- Do not package `LifeTimerService`. The APK is a bullhead leftover. PackageManager whitelist crash loops `system_server`.
- Snap `CameraLauncher` is disabled when the HAL has 0 cameras. That hid the icon on first boot. The HAL now reports **1** camera. First Snap open can still hit `PhotoModule.initializeFocusManager` index 0 on an empty list. Second open: `startPreview failed` (`isp_util_map_streams` sensor resolution **0x0**, iface→ISP link). No JPEG.
- Lights HIDL must write **only** `led:flash_torch` (GPIO 12). A write to `led:torch_0` can light the red indicator. The QS tile uses CameraManager, not this sysfs.
- The daemon probed **imx377** while the XML said `mot_imx230` because
  `sensor_init_probe()` in `libmmcamera2_sensor_modules.so` does not read the XML.
  It walks a sensor list compiled into that blob (`imx214`, `imx230`, `s5k3m2xx`,
  `imx377`, `s5k3m2xm`, `ov4688`, `imx258`, `ov5693`) and opens
  `vendor/lib/libmmcamera_<name>.so` for each. Only `libmmcamera_imx377.so` and
  `libmmcamera_ov5693.so` were on the image, so only those two probed, and
  `libmmcamera_mot_imx230.so` was never opened. The XML is read later, to match a
  sensor the kernel already accepted.
- Fix: drop the two bullhead sensor libraries and install the Clark library a
  second time as `libmmcamera_imx230.so`. The probe name comes from the file name,
  but the name that goes to the kernel comes from `sensor_slave_info` in the
  library, so the `imx230` slot probes as `mot_imx230`. Measured on the telephone
  2026-09-02: one probe, `msm_sensor_match_id: mot_imx230`, no imx377 and no ov5693.
- `/data/sensor/<name>/libmmcamera_<name>.so` is an external-sensor path in the
  same blob. It is a diagnostic only. Do not ship it: `/data` is late and the
  camera domain has no policy for it.

### Battery and charge

Compared to the community repository: [`README.md` Differences](README.md#differences-compared-to-the-community-repository).

- `power_profile.xml` uses battery capacity **3000** (BV-T5E). The bullhead value 2700 is not used.
- Overlay warning levels are 15 percent and 5 percent.
- Charge UI strings are 5 V 1.8 A and Qi 900 mA. The UI does not say PD or Quick Charge. Qi `wc-en` GPIO 2 and `wc-det` GPIO 14 match 4VM_08r.
- Settings Battery Health reads `bms/charge_full`, `charge_full_design`, and `cycle_count`.
- Health is `android.hardware.health@2.1-impl.talkman` (`health/HealthImpl.cpp`). It pins `bms/charge_full`, `charge_full_design`, `cycle_count`, and energy from `bms/charge_now` × `voltage_now`. Capacity still comes from `battery` (smbcharger proxy). No hardcoded 50%.
- Overlay `config_chargingFastThreshold` is 15 W. Charge UI does not say Fast Charge or PD.
- Dumpstate reads `battery`, `bms`, `usb`, and `dc`. Dumpstate lists torch/flash LED sysfs and `/dev/video*` (`bf43f49`). Dumpstate `getattr` on torch LED sysfs. Dumpstate does not write CCI scan.
- `sepolicy/dumpstate.te` lets `dumpstate` read `sysfs_batteryinfo`. SELinux stays permissive.

Kernel fuel-gauge and charger drivers live in `android_kernel_mmo_msm8994`, not in this repository.

#### Charger safety-timer latch (2026-09-05, measured)

- Symptom: USB `online = 1`, `charging_enabled = 1`, `battery_charging_enabled = 1`, 3.70 V, 10 percent, status **Discharging**, `current_now` a constant **−16 mA** with the screen on or off and with the input limit at 500 or 1500 mA. The system runs from VBUS; the battery path is off in hardware.
- Registers (SID 2): `CHGR_STS` `0x100E = 0x80` (charge type none, no hold-off), `CHGR_RT_STS` `0x1010 = 0x00` (no TCC, no inhibit), `BAT_IF_RT_STS = 0x00`, `CMD_CHG = 0x00` (enabled), `CHGR_CFG2 = 0x42`, `SFT_CFG` `0x10FD = 0x1B` (timer on, 768 min), **`MISC_RT_STS` `0x1610 = 0x05`**. Bit 2 is the third MISC interrupt, `safety-timeout` in `msm-pmi8994.dtsi`.
- Runtime `EN_BAT_CHG` toggles (the community `discharge_while_plugged` loop and a 4 s manual pulse), a USB input-suspend cycle, and `safety_timer_enabled = 0` (`SFT_CFG` → `0x3B`) do not clear the latch. VBUS removal is the only reset.
- Fix: kernel `7339221a798` `qcom,charging-timeout-mins = <0>` → `SFT_TIMER_DISABLE_BIT` at `hw_init`. Termination stays iterm 100 mA plus the fuel gauge. Boot-only flash.

### GPS

- CAF loc modules (`libgps.utils`, `libloc_core`, `libloc_eng`, `gps.msm8992`) install to vendor. `libloc_api_v02` / `libloc_ds_api` copy to `/vendor/lib*`.
- `init.talkman.gps.rc` chmods `izat.conf`, `sap.conf`, `flp.conf`, `lowi.conf` under `/system/etc` (the path the blobs open).
- Package `android.hardware.gnss@1.0-impl.talkman`.
- NMEA callback copies data to an owned buffer. CAF length must not go to HIDL `setToExternal` (that path caused SIGABRT).
- Locations with 0 satellites or position (0,0) are dropped.
- SUPL uses `wlan0`. The tree does not send IMSI.
- `sepolicy/gps_conf.te` and `location.te` let `location` (`loc_launcher`) and `hal_gnss_default` search `vendor_configs_file` and read `gps_conf_file`. They also read `izat.conf`, `sap.conf`, `flp.conf`, and `lowi.conf` as `vendor_configs_file`. SELinux stays permissive. No IMSI. No rild.
- `gps.conf` is in this tree (`gps/gps.conf` copied to system and vendor).
- Framework overlay `config_gpsParameters` matches that file: SUPL 2.0 MSB, NTP `pool.ntp.org`, XTRA `xtra3grc.bin`. There is no `GPS_LOCK`. There is no MSA.
- Vendor `sap.conf` (`e65e4b2`) uses NDK names ICM-206xx Accelerometer / Gyroscope, AK09912 Magnetometer, ZPA2326 Pressure / Temperature. `SENSOR_PROVIDER=2`. Not nanohub. Not SSC.

### Camera (2026-09-02, rear live preview)

- Kernel `#28` on this telephone (boot-only flash). `mot_imx230` probe succeeds.
  Snap shows a moving preview. Stills land in DCIM.
- CSI lane map is board-specific: `qcom,csi-lane-assign = <0x0423>` (IMX230
  DL0..DL3 to CSI0 LN2/LN1/LN3/LN0). Clark blob `0x4320` made CSID count
  packets with ECC errors and no VFE frame. XML `LaneAssign` matches 0x0423.
- 20nm CSIPHY MISC1 is stock CAF (`00/04/28/18/08`).
- HAL1 dumpsys `Orientation: 0` because XML/DT `MountAngle` was **360**.
  Rear module is **90**. XML and DT updated. Open Snap after cameraserver restart.
- Front SMIA is still not a CameraId. AF / OIS not started. No FlashName.

### Camera (2026-09-02, after first boot)

- CCI scan on the telephone: rear CSI0 / CCI **master 1** ACK write **0x20**,
  id **0x0230**. That is IMX230. Master 0 sid **0x30** chip **0x0250** is not the
  pixel array. Kernel DT `qcom,slave-id = <0x20 0x0016 0x0230>` is that
  measurement. It is not an invented id.
- Clark `libmmcamera2_sensor_modules.so` is on `/vendor` (list includes
  `mot_imx230`). Linker also needs `libflash_sky81296.so` and
  `libmotocalibration.so` at load. XML still has no FlashName / OisName /
  ActuatorName / EepromName. Torch is GPIO 12.
- Kernel `#21`: HAL **1** camera. `openCamera` rc 0. Snap preview still fails
  (ISP `sensor resolution: 0x0`). CSID ioctls seen: INIT and RELEASE. No
  `CSID_CFG` before the ISP error. No JPEG.

### Camera

- XML `SensorName` is `mot_imx230` for CameraId 0.
- Snap overlay is CameraId 0 `mot_imx230` HAL1. `support_camera_api_v2` is false. There is no Dual SIM CameraId 1.
- There is no CameraId 1. Front sensor name is not known. Iris `qcom,camera@2` is disabled. No iris XML.
- CAMERA-IDENT: CCI master 1 is a bus index. Rear `qcom,slave-id` is the **measured** CCI1 ACK: write **0x20**, id register **0x0016**, chip **0x0230**. Clark blob still sends revision I2C to **0x34**; the kernel uses **0x20**.
- `BOARD_QTI_CAMERA_32BIT_ONLY` is true. `USE_CAMERA_STUB` is false.
- `system.prop` and `vendor.prop` force HAL1: `persist.camera.HAL3.enabled=0`. `vendor.prop` also sets IS type 4, TNR off, EIS enable (unused while HAL3 is off).
- Media profiles: rear 3840×2160 at 30 fps, H.264 (IMX230). No HEVC encode. No 4K60.
- Kernel DT `msm8992-chi.dtsi` includes `talkman-camera.dtsi`, `wlan.dtsi`, `leds.dtsi`, `thermal.dtsi`, `usbc.dtsi`, and `pil.dtsi`.
- LVS1 is always-on. `cam_vio` is not in rear or front cam-vreg / power-seq.
- OIS `.kar` files are in COPY_FILES (`6e4d4c2`). CAF `msm_ois` does not `request_firmware` those `.kar` files. There is no `libmmcamera_ois_bu24210.so` in the dumps. Do not make a stub library.

### Display and lights

- Duke AMOLED is command-mode. LAB/IBB mode is amoled at 4.6 V. Always-on display is false. Pickup pulse is false.
- Recents is SystemUI `OverviewProxyRecentsImpl` on the software 3-button navbar. There is no capacitive APP_SWITCH.
- Overlay `config_deviceHardwareKeys` is 96 (CAMERA plus VOLUME). Wake keys are the same. There is no APP_SWITCH key.
- Light HIDL 2.0 writes lcd-backlight and RGB sysfs. Torch writes only `led:flash_torch` (`d92e6c3` also wrote `led:torch_0`; that is the red indicator). Torch GPIO is **12**. HIDL 2.0 has no `Type::FLASHLIGHT` enum; torch stays on the liblight `LIGHT_ID_FLASHLIGHT` path and the `QCameraTorch` GPIO LED backend in the camera HAL. Kernel `flash.dtsi` is PMI8994 qpnp-flash-led with that GPIO. sepolicy `hal_light` sysfs_leds matches those names (`6a8f621`). There is no leftover `led::flash_torch`.
- Rear torch is MSM GPIO 12 into flash driver IC N1400 TORCH pin. I2C address is not on the drawing. There is no `qcom,slave-id`.

### Loudspeaker (TAS2553 battery guard, 2026-09-05, kernel `e65984971a3`, not yet on the telephone)

- Reference: TI TAS2553 datasheet SLAS978B (Sept 2013, rev. Feb 2014), sections 7.3.10 Battery Tracking AGC, 7.5.4, 7.5.13-7.5.17, 7.5.20, 7.5.27, 8.3 Initialization, 9.3 Boost Supply Details. TAS2552 SLAS898B checked for the 0x0D init value.
- Root cause of the PMIC power-cycle at 15 dB: the codec probe wrote CONFIG2 = 0xE3, which leaves LIM_EN (register 0x02 bit 2, "Battery Tracking AGC Enable") clear. Nothing limited the boost input current (peak 2.5 A) on a sagging pack. Gain 0x12 (11 dB) was the workaround.
- Driver `sound/soc/codecs/tas2552.c` now takes optional DT properties; without them the registers stay at chip defaults:
  - `ti,limiter-enable` sets LIM_EN.
  - `ti,battery-guard-inflection-mv` writes register 0x0B INFLECTION (0x6D = 3.00 V, 17.33 mV per step, 0xFE = 5.50 V).
  - `ti,battery-guard-slope-mv-per-v` writes register 0x0C SLOPE (0x00 = 1.2 V/V, 37.3 mV/V per step).
  - `ti,limiter-attack-us-per-db` writes 0x0E ATTACK_TIME[2:0] (20 µs/dB, then 350 µs/dB per step).
  - `ti,limiter-release-ms-per-db` writes 0x0F REL_TIME[3:0] (50 ms/dB, then 105 ms/dB per step).
- talkman `audio.dtsi` values: inflection 3600 mV → 0x0B = 0x90; slope 6000 mV/V → 0x0C = 0x81 (chip default is 0x80 = 5.97 V/V); attack 20 µs/dB → 0x0E[2:0] = 0; release 575 ms/dB → 0x0F[3:0] = 5 (register default). `ti,pga-gain` is back to the chip default 0x16 (15 dB, PGA_GAIN = N − 7 dB). If the telephone still resets at full volume with the guard on, go back to `<0x12>`.
- Register 0x0D initialisation value is now the TAS2553 one, 0xA9 (SLAS978B 8.3). The driver had the TAS2552 value 0xC0 (SLAS898B). Both datasheets call 0x0D reserved; the summary table names it "Limiter Level Control", so there is no separate user limiter level register on this part.
- Check on the telephone: `cat /sys/bus/i2c/devices/*-0040/vbat_mv` during playback gives the amplifier's own VBAT reading (register 0x19, 0x50 = 2.5 V, 17.33 mV per LSB). It reads 0 while the amplifier is in software shutdown. Compare with `/sys/class/power_supply/battery/voltage_now`. dmesg at probe prints `silicon version 0x8` for a TAS2553 and the four guard registers.

### Other

- NFC node is `/dev/pn547`. Firmware matches WOA `nxppn547fw.dat`. Sony 8.1 dump is leftover. `libpn547_fw.so` path is `/system/vendor/firmware` (`749c1c0`). Kernel `nq-nci` already has 250 ms timeout and VEN without eSE. GPIOs: IRQ 29, VEN 30, DWL 94. `sepolicy/nfc.te` is PN547 (no FeliCa).
- `bluetooth/bt_vendor.conf` is QCA6174 leftover (`988ad95`): UART `/dev/ttyHS0`, `USE_CONTROLLER_BDADDR=TRUE`. BD_ADDR is persist `/persist/bdaddr.txt` or QCA OTP. No sample MAC in this file.
- TWRP and `BoardConfig` use `TARGET_KERNEL_CONFIG := mmo_defconfig`.
- `audio_platform_info.xml` is QUAT_MI2S (TAS2553).
- `configs/powerhint.xml` is MSM8992 (`platform="msm8992"`, A57 ceiling 1824000 kHz).
- Frameworks overlay is `overlay/frameworks/base/core/res/res/values/config.xml`.
- lineage-sdk overlay leftover (`ef27b11`): no prox-on-wake, no `color_temp` LiveDisplay, no FPC.
- Wi-Fi overlay leftover (`004a8fb`): QCA6174, no LGE strings. `hostapd` / `wpa` overlays leftover (`81aff9c` MATCH `e4b23cf`) stay WPA2-PSK 11n. No SAE, no 6 GHz AP, no VHT AP.
- Wi-Fi leftover also (`ecf0818`) sets `config_wifi5ghzSupport` true. `config_wifi6ghzSupport` and `config_wifi11axSupportOverride` are false. SAE upgrade and SoftAP SAE are false. Connected, P2P, and AP MAC randomization are false. Spatial streams are 2. There is no generated MAC.
- Wi-Fi leftover also sets `config_wifiSaeUpgradeOffloadEnabled` false, `config_wifi_softap_acs_supported` false, `config_wifi_softap_ieee80211ac_supported` false, `config_wifiSoftapIeee80211axSupported` false, and `config_wifiSoftap6ghzSupported` false. Fast BSS transition and background scan stay true. SoftAP 2 GHz / 5 GHz / 6 GHz channel lists are empty.
- Wi-Fi leftover also sets `config_wifi_revert_country_code_on_cellular_loss` true and `config_wifi_turn_off_during_emergency_call` true. Country is init SKU, not RIL MCC. `config_wifi_tcp_buffers` is 524288,6291456,8291456,524288,6291456,8291456.
- Wi-Fi leftover also sets `config_wifi_batched_scan_supported` true. Idle receive current is 1 mA. Active Rx is 105 mA. Tx is 235 mA. Operating voltage is 3700 mV.
- Overlay leftover also sets tethering upstream types 0 / 1 / 5 / 7 (mobile, Wi-Fi, HIPRI, Bluetooth). `skip_restoring_network_selection` is true. `config_hotswapCapable` is true leftover. That is not Dual SIM. There is no rild.
- Overlay leftover also sets `networkAttributes` for wifi, mobile, MMS, SUPL, DUN, HIPRI, FOTA, IMS, CBS, IA, Bluetooth, ethernet, and mobile_emergency. `radioAttributes` are 1 / 0 / 7 / 9. `config_mobile_tcp_buffers` lists LTE through EVDO sizes. `config_switch_phone_on_voice_reg_state_change` is false. There is no rild. That is not Dual SIM.
- Overlay leftover also sets `config_device_respects_hold_carrier_config` false. Camera leftover sets `config_camera_sound_forced` false. Launch and lift gesture sensor types are **-1**. Double-tap power for camera is true. There is no ToF / LDAF. There is no Dual SIM CameraId.
- Overlay leftover also sets rounded window corners false. Sustained Performance Mode is true. System navigation keys are true. HWC `setColorTransform` is accelerated. Auto power modes are true. Nearby GMS Messages and Discovery are in `config_deviceDisabledComponents`. Wi-Fi Display is true. Protected WFD buffers stay false. SD card accessibility is true.
- Overlay leftover also sets `config_showNavigationBar` true, `config_hasRecents` true, `config_navBarInteractionMode` 0, and `config_swipe_up_gesture_setting_available` true. That is software 3-button. There is no capacitive APP_SWITCH.
- Overlay leftover also sets `config_cellBroadcastAppLinks` true. Intrusive notification LED is true. Default LED color is white. LED on is 1000 ms. LED off is 4000 ms. Intrusive battery LED is true. Multi-color battery LED is true. Safe media volume index is 5.
- Overlay leftover also sets BLE peripheral true. Max scan filters is 1. Max advertisers is 4. Bluetooth operating voltage is 3300 mV. HFP inband ringing is true. Headset jack uses `/dev/input/event` (`config_useDevInputEventForAudioJack`). There is no generated MAC.
- Vendor COPY_FILES has no IMX377 and no OV5693. It also has no
  `libactuator_lc898212xd*.so` and no `brcb032gwz` / `m24c64s` eeprom: those are
  bullhead and no library on this image names them. `libmmcamera_mot_imx230.so`
  asks for `mot_lc898212xd`, and no dump has that actuator, so the XML keeps no
  `ActuatorName`.
- lk2nd talkman DTS: `qcom,board-id = <26 0>` and `qcom,msm-id` `0x0001001a`. That is not a CCI slave-id.
- Workspace `tools/cci_scan/Android.mk` builds `/system/bin/cci_scan`. The binary does not contain slave addresses.
- Lineage `BUILD_FINGERPRINT` is `Microsoft/talkman/talkman:11/RQ3A.211001.001/1:user/release-keys` (`44cb3c5`).
- Settings overlay leftover (`2fca2c7`): no `color_temp`, no Bell IPv4, no FPC. `config_show_mobile_plan` is false. Camera laser overlay is false. `config_face_enroll` is empty.
- There is no CellBroadcast Bell MCC overlay (`values-mcc302-mnc610`). Talkman is not a Bell SKU.
- Framework overlay leftover (`b045cc4`): no `android.hardware.fingerprint` permission XML. No FPC HAL.
- `sepolicy/rild.te` leftover is unused. There is no rild package.
- Bluetooth overlay leftover: `profile_supported_sap` is true. There is no generated MAC.
- `init.talkman.rc` imports camera/nfc/gps. There is no duplicate `qcamerasvr` start. There is no CCI echo.
- Tethering hotspot provision arrays are empty (no LGE entitlement URL). `privapp-permissions-talkman.xml` dropped `com.lge.entitlement`.
- Mixer speaker path is QUAT_MI2S (TAS2553). Speaker-prot ACDB IDs are **14**. WCD SPK DRV is not wired.
- `init.talkman.bt.sh` leftover is QCA6174 persist `/persist/bdaddr.txt` or controller OTP. No generated MAC (`0d7a854`).
- `init.talkman.power.sh` leftover takes A57 offline then plugins cpu4/cpu5. Permanent offline is charger-only (`d2c43fb`).
- `extract-files.sh` dests match COPY_FILES. 32-bit `mot_imx230` and bu24210 `.kar` only. Banned dests: IMX377, OV5693, `libactuator_lc898212xd`, brcb032gwz, m24c64s, nanohub, OMADM, LGE entitlement, LifeTimer.
- `libgoog_eis_armeabi-v7a.so` and `libgoog_rownr.so` are **not** banned. They are
  `dlopen()` names in `libmmcamera2_imglib_modules.so` and `libmmcamera_imglib.so`,
  both of which ship, and `vendor.prop` sets `persist.camera.eis.enable=1`.
- `libmmcamera_imx230.so` is a second install of `libmmcamera_mot_imx230.so`, not a
  dump path. `setup-makefiles.sh` keeps it in a `derived` set, so
  `proprietary-files.txt` stays a pure dump manifest for `extract-files.sh`.
- WCNSS `wifi/WCNSS_qcom_cfg.ini` is QCA6174 2×2 (`gEnable2x2=1`, `gNumRxAnt=2`). No 11ax, no 6 GHz, no WPA3/SAE ini keys. MAC is not in this ini.
- Kernel `wlan.dtsi` is QCA6174 CNSS on PCIe0. The DT does not contain a MAC address.
- `init.talkman.usb.rc` is `g_android` sysfs. `sys.usb.configfs=0`. `BoardConfig` `androidboot.usbconfigfs=0`. No `/config/usb_gadget`. Default `persist.sys.usb.config=adb`.
- Thermal HAL package is `thermal.talkman` (`thermal/thermal.c`, vendor partition). `thermal-engine-8992.conf` copies to `/vendor/etc`. Not a P0 meter pass.
- Fluence UUIDs in `audio_effects.xml` are mic AEC/NS. They are not the TAS speaker path. `voice_processing` leftover is the same Fluence AEC/NS (`43b6f35`).
- `config.fs` assigns camera / nfc / gps AIDs (`a83a092`). Leftover bullhead caps stay.
- Overlay telephony `config_msim` is false (`f1b93a2`). Single SIM. No rild. Dual SIM is not this product.
- `dataservices` leftover is `librmnetctl` / `rmnetcli` for MSM8992 `rmnet_data`. It is not rild.
- `BoardConfig` leftover is QCA BT (no BCM). `BOARD_USB_CONFIGFS` is false. No FPC (`5f1d786`).
- GNSS leftover does not put a stock AOSP impl VINTF on the HIDL package (`903abd6`). `manifest.xml` lists GNSS and camera.provider. Health, power, and vibrator are `vintf_fragments` only. No radio. No FPC (`55b29f2`).
- Vibrator HIDL 1.0 `android.hardware.vibrator@1.0-service.talkman` writes qpnp-haptic `timed_output`. It is not the AOSP passthrough impl.
- QCOM `time_genoff` MATCH MSM8992 (`565f425`: ATS_DRM, ATS_TOD_MODEM).
- Kernel USB-C leftover is iCE5LP2K + HD3SS460 UFP mux. No PD (`2c5bf855dfd`).
- Kernel Duke WQHD leftover is dual-DSI command panel. TE is GPIO 10. Reset is GPIO 78 (`7fcefef793f`).
- TWRP overlay battery.capacity is 3000 (`cea7f03`). Kernel FG leftover cutoff/low is 3200/3500 (`91c0c0317c3`).
- VoLTE, VT, and WFC overlays are false. There is no rild package.
- CarrierConfig overlay sets IMS, VoLTE, WFC, and VT false. There is no Dual SIM.
- Telephony overlay IMS packages are empty (`config_ims_mmtel_package`, `config_ims_rcs_package`). Video-calling fallback is false. RTT is false. 5G DSDS is false (`49762ef`).
- Telephony leftover also sets `config_allow_hfa_outside_of_setup_wizard` false, `config_requestNetworkScan_disable` true, and an empty `config_simless_emergency_rtt_supported_countries` list. HFA is not SprintDM. Talkman is not a Sprint SKU. There is no Dual SIM.
- Telephony leftover also sets `config_enabled_lte` true, `config_support_simless_emergency_rtt` false, and empty `config_volte_provision_error_on_publish_response` / `config_rcs_provision_error_on_publish_response` arrays. There is no rild.
- Telephony leftover also sets `send_mic_mute_to_AudioManager` true and `hac_enabled` true. There is no rild.
- Telephony leftover Sprint MCC `values-mcc310-mnc120` still names SprintDM carrier settings. `support_swap_after_merge` is false. Talkman is not a Sprint SKU. There is no rild.
- ContactsCommon leftover (`f3b8ec1`) sets `config_allow_sim_import` false for Sprint MCC 310-120 / 311-490 / 311-870 / 312-530. That is not Dual SIM import.
- `media_codecs.xml` is Venus VFE44, 3840x2160 at 30 fps. There is no HEVC encode.
- `libshims` keeps `libcutils_shim`. Bullhead audio and empty sensor shims are gone.
- NFC overlay leftover (`1ccb479` MATCH `54afc57`): PN547, `enable_nfc_provisioning` false. No FeliCa SKU bools. `libnfc-nci.conf` is untouched. GPIOs stay in kernel `nfc.dtsi`.
- Bluetooth overlay is QCA6174. There is no generated MAC.
- `sepolicy/bluetooth.te` leftover is QCA6174 Rome. There is no generated MAC. SELinux stays permissive.
- Thermal HAL uses MSM8992 TSENS type names. Init chmod uses thermal_zone type and temp.
- Kernel ADC leftover names PA thermistors `pa_therm0` and `pa_therm1`.
- Vendor COPY_FILES for PIL use adsp, venus, and cpe. They do not use qcadsp8992.
- Kernel SD card detect is PM8994 GPIO 8. Haptic is PMI8994 ERM. HDMI 5 V enable is PM MPP4.
- There is no ORIGA2 Linux driver. Unknown pack charge uses OCV.
- `ueventd.talkman.rc` labels jpeg0 / jpeg3, video/media, flash_0/1 torch_0/1 flash_torch, pn547. No jpeg1/jpeg2. No `led::`.
- Camera sepolicy already covers vendor lib + XML. Init does not write CCI scan. SELinux stays permissive.
- Wi-Fi MAC comes from factory DPP. The image does not contain a MAC address.
- Sensors HAL is `sensors.talkman.so`. No BMI160. No nanohub. SAP names match ICM-206xx / AK09912 / ZPA2326.
- Speaker volume curves are AOSP defaults for TAS2553. Bullhead WCD DRC curves are gone. TAS PGA default is **11 dB**.
- TWRP kernel path is `kernel/mmo/msm8994`. TWRP config is `mmo_defconfig`.
- OTA assert is `talkman` only (no bullhead, no angler).
- Updater overlay leftover points at `Android4Lumia950/julian-ota` `talkman.json` and `changelog.txt`. Official `download.lineageos.org` bullhead/angler URLs are not used. Blocked-upgrade wiki is the personal device tree, not wiki.lineageos.org.
- SELinux stays permissive for bring-up.
- Protected Wi-Fi Display buffers are off.


## 2026-11-06: original Windows single autofocus

Installed a guarded, system-wide original NIPS rear single-AF path for central
unzoomed preview, using the owner factory calibration and an isolated
camera-UID worker. Actual ISP14x14 windows, SOF/configuration acknowledgement,
full-region pixel counts and hardware lens acknowledgements are checked.
Camera1 single/repeat/manual-auto, standard Camera2 preview+YUV autofocus and
both sensors' public preview/calibration paths pass on the phone. Native
continuous/touch/zoom and unknown-viewport paths remain; live auxiliary3A and
motion still use original constructor defaults. This is not full Windows
parity or an optical quality claim. Product modules, init configuration and
system default are included in new built images; no images were flashed.

### 2026-11-06 — original single-AF regions and public metadata

Extend the live owner-calibrated NIPS AUTO path from the central window to a
single ordinary/touch CAMIF region without zoom. Pass the actual requested
rectangle to Windows, follow its14x14 window/config transitions, preserve
unchanged locks and cancel on region changes/reset. Six independent original-PE
geometry cases and real Camera1 left/right/reset plus four Camera2 regions pass.
Preserve face/multiple/unknown viewport native fallback. Optical equivalence and
Camera2 active-array mapping are not proven: RAW_DIMENSION still returns zero;
a deferred-query trial was rolled back.

Reject absent/malformed native RGB tone curves at the public HAL boundary;
empty curves previously crashed Android TonemapCurve/result-key reads. Both
public cameras now enumerate their live result keys and keep original color/LSC
metadata. No invented curve, new photo, reboot, kernel/partition flash or main
camera APK replacement. Full Windows AE/AWB, CAF, motion and image processing
parity remain incomplete.


### 2026-11-06 — real parameter GET and Windows crop coordinates

Resolve the Clark GET14/kernel G_SESSION_ID14 collision with a pinned GET-only
alias20 bridge; no kernel changes or placeholder sensor dimensions. Original
native MCT dispatch/copyback tests pass, and real Camera2 reads4992x3744 rear
and2592x1944 front. Extraction preserves the matching bridge and rejects
unknown prebuilt hashes.

Use real symmetric Windows unbinned readout windows for Camera2 coordinates,
preserving sensor offset176 for4:3 and368 for16:9 instead of rescaling the
whole RAW active array. Intersect out-of-window regions rather than shifting
them inward. Four live public ROI rectangles map exactly; both side Windows BF
windows match Camera1. Seventeen native geometry cases pass. Existing original
AF/color/LSC calibration preserved; full optical/AE/AWB/CAF parity not claimed.


One planned ordinary reboot verifies persistent deployment: init starts the
original AF worker and both LSC workers as camera UID/domain without manual
launch. Boot partition SHA remains unchanged. Seven camera regressions and
five region sessions pass again after boot; both side BF windows still equal
Camera1 and four Camera2 rectangles still map exactly. The16:9 preview works
through native AF fallback where its viewport guard excludes original AF.

### 2026-11-07 — original AF consumes measured frame brightness

Feed original Windows global-histogram normalization, WB projection and
196-byte brightness analysis from completed real ISP44 R/B/Gr/Gb histograms.
Require the exact BF frame and AF object's MCT session, copy heap data before
native ACK, freeze the latest measured session WB with each histogram, and
reject stale/out-of-range inputs. The native event is never modified; its
checked callback is restored when the AF object is destroyed. Protocol3
endpoints are installed together; qcore hooks and all owner calibration stay
unchanged. This does not implement a Windows AWB solver or spatial metering.

Separate the six-second missing-input watchdog from a20-second whole-search
limit, allowing a real slow-exposure lens sweep to finish. Count consecutive
invalid frames independently of total bootstrap frames. Real success/failure
states remain authoritative. Native original IPC matches61 independent PE
frame calls/6344 bytes;1064 cache assertions and nine invalid packets pass.
Isolated actual-library tests verify ACK failure and missing-input recovery
without hardware. Diagnostic Camera1 waits for a genuine completion instead
of prematurely advancing after3.5seconds; main camera app is unchanged.

### 2026-11-07 — typed AF exposure inputs and fresh completion notifications

Preserve the original20-byte AF AE input with its actual byte/uint16/int16
types. Forward fresh real native exposure/converged inputs and analog gain
only when a fresh sensor register-program snapshot has the same requested Q8
gain. The snapshot retains the original calculator request and quantized
components, matched to register pair and line count; no multiplication of
rounded components is used to reconstruct the request. Sensor calculation and
register-buffer comparisons cover256 cases,28672 unchanged register bytes,
including232 requests whose quantized product differs from the original request.
Existing color/LSC exports remain compatible. This is not proof of a hardware
ACK or exact exposure-applied frame; original AWB-derived lux, target distance,
flash state, motion and the full Windows AEC solver remain unported.

Publish a terminal single-AF completion once and keep its real cached status.
The donor utility forces completion even when its force argument is zero;
repeating it allowed a later Camera1 trigger to receive an old outcome before
the new search began. Real repeated-AF checks now correlate both callbacks
with their own original start and terminal decision.370 typed AE fixtures and
61 complete AF replies match independent original Windows machine execution.

### 2026-11-07 — original global AWB lux feeds single autofocus

Port the original AWB channel-histogram mean/lux subpath, retaining integer
channel rounding, float32 averaging, original4be27c instructions and fixed
aperture LUT from the actual original tuning (rear190/front240).152 isolated
cases for both modules match independent original-PE execution. No physical
lux is inferred from Qualcomm lux_idx. Full AWB/AEC solvers remain incomplete.

Protocol4 couples measured same-BF-frame histogram with a fresh matching
AEC/register-program gain request. Accepted original lux replaces only AE20's
first word; unavailable association retains explicit default300. Exposure is
latest requested/program data, not a proven sensor-applied frame. Helper and
worker are updated as a checked pair; request size/geometry stay unchanged,
reply appends availability/lux, version3 is rejected.61 original AF replies,
60 histogram/lux analyses and6832 bytes match;13 malformed packets are rejected.

### 2026-11-07 — original owner-calibrated AUTO AWB, both cameras

Run the original64x48 Windows region/histogram normalization and full AUTO AWB
adapter with actual rear/front owner NVM and DCC. Apply full RGB gains/CCT to
supported native AWB events globally.80 independent original-PE/native full
replies (10560 bytes) agree, including temporal outputs and curve weights for
the supplied sequences. Real same-frame BG/BHIST is copied; exposure/gains
remain latest AEC/register-program association, not proven applied-frame data.

Keep native MCT delivery independent of the math socket: queue only the latest
real frame and discard old session epochs. A synchronous first trial delayed
some AF histogram joins; the asynchronous path preserves the existing20ms
join and passes the unchanged strict real AF tests. Private paused-worker
checks prove nonblocking forwarding and stale-reply rejection. Original AF,
color/LSC, rear sensor and boot are unchanged. The front library adds only a
snapshot;55 cases preserve its exposure calculation and all eight registers.

Preserve manual modes and flash fallback, freeze actual applied original gains
on AWB lock, and automatically start both math services after a normal boot.
The inherited Camera2 AWB_LOCK/state reporting defect remains documented;
held gains are verified independently. Full Windows AEC/flash/CAF and complete
image processing are still incomplete; no optical1:1 claim is made.

Actual Camera1 live controls have headerword+12=0, while cached initial and
Camera2 controls have1. Accept both validated layouts for typed op/value16/20;
a strict1-only guard incorrectly ignored Camera1 changes. Real native control
logs and public readbacks now verify DAYLIGHT/AUTO/LOCK/UNLOCK in both cameras;
software guard tests also cover a lagging native AUTO event after manual mode.

## 2026-11-07: original AWB presets and full WB consumers

Both sensors use the original owner-calibrated AUTO and four mapped preset branches globally. Protocol2 preserves existing AUTO results;528 complete replies compare bit-for-bit against independent original PE execution. Native Q3A mode/lock epochs gate live delivery; callbacks do not block on math sockets.

Owner color processing now prefers the complete112-byte original AWB output and exact92-byte CResults WB layout, including original CCT, gains, lux and curve weights. LSC can consume original AWB CCT directly instead of reconstructing CCT from quantized final gains; original gain fallback and native geometry/packing remain. Private full-color and LSC math/transport tests precede real Camera1/Camera2 and RAM-JPEG validation. Full Windows optical/control/processing parity remains unproven. No NVM mutation or partition flashing.

2026-11-07: Original Windows AF/AWB physical exposure inputs
- Route only the pinned integrated Q3A core's undefined AIS import through a transparent observer; preserve all native code/relocation/AF addresses and native exposure decisions.
- Derive original rear/front AWB integration time from matching current native sensor LL/VT/FLL and register-program lines, with fresh/session/mode guards and unchanged fallback. Do not classify active clocks from cropped image dimensions.
- Revalidate fixed rear exposure programs against fresh native context for original single-AF input. Preserve actual timestamps; retain analog gain after200ms without inventing I2C/applied-frame feedback.
- Validated8 genuine original-AWB PE/native exact replays,4 real public AF sessions and both-camera preview/control/full-resolution RAM-JPEG/metadata regression tests. Full Windows camera parity and long shifted-integration timing remain unproven; no NVM, system or boot writes.

2026-11-08: Global original AWB during manual exposure and slow frames
- Observe actual public AEC enable53 independently of native automatic callbacks; retain the original native controller and all callback values/returns. Track each live native sensor configuration until reconfiguration/destruction, using its unique real clock tuple.
- Feed both cameras' original owner-calibrated AWB with actual manual register PROGRAM gains/integration. Preserve V1 snapshots and add optional V2 coarse/shift/FLL detail. Rear long-integration rounding is included; sensor gain calculations and every programmed register remain unchanged.
- Derive slow-frame result validity from actual programmed FLL/shift and reject results when the current exposure/gain/frame program changes. Keep the short math deadline, nonblocking MCT, session/mode guards and original WB color/LSC transport.
- Tests cover unchanged original register/gain calculations, public AUTO/manual/AUTO, rear0.8/1/2/4s and10ms return, front0.8s, independent original-PE/native AWB replay and both-camera public AF/JPEG/calibration regressions. Full Windows AEC actuation, processing and optical parity remain incomplete; no partition/NVM writes.

## 2026-12-23: sound, automatic brightness, vibration, sensors, camera diagnostics

State flashed on the test phone on 23 December 2026. The phone boots, takes photos and the services
run; what was not compared or measured is said below.

- Camera (W13, W13b, L2): optional diagnostic recording of AE, AF, ISP, CPP and gyroscope data
  (`persist.vendor.camera.talkman.re16.diagpack`, off by default); optional wait for focus
  (`re16.cafwait`); the Hill flash can be tied to the sensor frame (`re16.flashesensor`). The flash stays
  disabled until it is acknowledged by hand after every boot.
- Audio: Bluetooth calls use the Windows calibration ids; 14 mixer paths for a ringtone on the speaker
  and Bluetooth at the same time; an FM route, off by default (patches/hardware/qcom/audio/0002).
- Automatic brightness: the lux to nit curve of Windows and the light sensor's factory calibration of
  each phone, copied at boot from its DPP partition. Not compared with a lux meter.
- Vibrator: HIDL 1.3 with the Windows levels (1972 mV, 3596 mV start pulse for 20 ms). The start pulse
  needs 100 ms of rest first; that limit is ours, NOT 1:1 with Windows.
- Power HAL: caps are lifted again after low-power mode; the camera boost is not undone by a hint.
- GNSS: NMEA is copied within the length given by the modem (one byte past the buffer was read before).
- Gyroscope: the register and the scale now both say +-2000 degrees/s.
- Step counter and detector are not declared any more, because no HAL provided them.
- zram: LZ4 can be chosen at build time (`TALKMAN_ZRAM_COMP=lz4`) with the current kernel; LZO stays the
  default because LZ4 was not clearly faster on the phone.

## 2026-12-25: camera state ownership, measurement tools

Built from source and tested on the host only; NOT yet installed or tried on a phone.

- Camera: exposure compensation, timing and touch regions belong to one camera session and are dropped when
  it closes. A finished continuous focus keeps reporting its real result; it was repeated as failed.
  A frame seen twice no longer counts as a stable exposure. The front analog and digital gains are published
  together. A rear gain pair that no calculation matches is reported as unknown instead of the previous gain.
- Camera: if a lost buffer arrives between the rescue decision and the flush, the rescue is cancelled.
- Camera: output and input buffers of the ARC service must be different files.
- Exposure lock: a fresh first result under the lock is still applied and then held, as before.
- GNSS: the missing line end is restored only for one complete NMEA sentence with a valid checksum.
- zram: debug builds can select 896, 1152 or 1536 MB (`tools/perf/ZRAM-AB.md`); the default is unchanged.
- Tools: stricter comparison of performance runs, camera latency, eMMC windows and audio loop checks; the
  camera APK check needs the reviewed manifest.
