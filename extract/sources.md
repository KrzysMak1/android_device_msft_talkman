# Where every proprietary file comes from

This table is the technical companion of `docs/EXTRACT.md`. The numbers match
`sha256-manifest.txt` (569 rows; the two `stale` ones are optional). A hash in the manifest is a fact about a file, not
the file itself, so the manifest can be published.

How the origin was proven: each file of the working tree was compared by SHA-256 with
the Nexus 5X factory image, and by git blob hash with the public Clark and community
repositories (see the audit file `vendor-provenance.json` kept by the maintainers).
"Origin known" below always means "bytes identical to that source".

| Group | Files | Size | Origin (what you must have) | Exact version | `extract-all.sh` option |
|---|---:|---:|---|---|---|
| `bullhead` | 257 | 143 MB | Google Nexus 5X factory image. Qualcomm user space: RIL/QMI/IMS stack and daemons, Adreno GL/CL, GNSS (loc/izat/lowi), CNE, DRM (Widevine), audio (acdb), ATFWD, Wi-Fi board data `bdwlan30.bin` and the Wi-Fi driver defaults `WCNSS_cfg.dat` (written to `wifi/WCNSS_cfg.dat` of the device tree). | `bullhead-opm3.171019.014-factory-79f53247.zip`, Android 8.1.0, SHA-256 `79f532473db66f4a494229198d967601e104a4a2f7acbfa246ce512c43926f29`, from `developers.google.com/android/images` (file served from `dl.google.com`). Files come from `vendor.img` (219) and `system.img` (39, including the patched one). | `--bullhead` |
| `bullhead-patched` | 1 | 14 KB | Same image. `lib64/libvss_nv_core.so` with a 2-byte change (`extract/patches/libvss_nv_core.json`). | same | `--bullhead` |
| `clark` | 137 | 12.5 MB | Motorola Moto X Style / Pure Edition ("clark"), LineageOS 17.1 vendor blobs: `mm-camera` ISP/3A modules, `mot_imx230` sensor and chromatix libs, IMX230 PDAF, LC898212 actuator libs, `thermal-engine` (+ conf), BT `nvm_tlv_3.2.bin` / `rampatch_tlv_3.2.tlv`, `libacdb*`/`libaudcal`/`libadiertac` (32+64 bit), `libaptX*`, `libOpenCL`. | Repository `TheMuppets/proprietary_vendor_motorola`, branch `lineage-17.1`, commit `e7d7ee73da86b24f2cf626fc7438491bb7dc15b2`. Files are under `clark/proprietary/`. | `--clark` |
| `clark-patched` | 1 | 112 KB | Clark `vendor/lib/liboemcamera.so`, then the 1-byte change done by `camera/compat/patch_getparm_dispatch.py` (the script pins the input hash). | same commit | `--clark` |
| `community` | 14 | 14 MB | Files that only exist in the community talkman vendor repository: `cnd`, `msm_irqbalance`, `libril-qc-qmi-1.so` (8 bytes different from the bullhead one), NFC (`nfc_nci.msm8992.so`, NFC HAL impl), `bluetooth.default.so`, `libslimclient`, `libperipheral_client`, `thermal-engine-8992.conf`, `rcsservice.xml`, `qcrilhook.jar`, `ice40.bin`. Their upstream build (not bullhead OPM3, not Clark) is not documented. | Repository `Android4Lumia950/android_vendor_msft_talkman`, branch `lineage-18.1-julian` (tree `4bc7a01f54695440487332583fab8974f6be174d`). Files are under `proprietary/`. | `--community` |
| `lumia` | 108 | 76 MB | The Lumia 950 itself (Windows 10 Mobile), see below. | Phone RM-1104 (board 4VM_08r), Windows 10 Mobile 1511, build 10586, FFU `RM1104_1078.0053.10586.13169.15218.034DB1_retail_prod_signed.ffu`. Other models or builds give other hashes. | `--lumia` (and `--fwrepo`) |
| `lcm` | 2 | 0.5 MB | `camera/windows_color/windows-{rear,front}-color.lcm`, tables of 481 x 481 colour matrices. Computed on your PC by `extract/lcmgen.py`: the original Microsoft code of `qccamcore8992.sys` (`windows-iq-mapped.bin`) runs in the Unicorn CPU emulator on the camera tuning file (`windows-rear.dcc` / `windows-front.dcc`) and the result is packed (lossless row RLE). About one minute per table. The only Python package outside the standard library: `unicorn` (`python3 -m pip install --target extract/.pylib unicorn`). Written to the device tree (`@device/camera/windows_color/`), ignored by git. | the `lumia` rows `windows-iq-mapped.bin`, `windows-*.dcc` | automatic after `--lumia` |
| `lumia-appx` | 4 | 0.6 MB | Four sample pictures of the Windows "Color profile" page (`Assets/Images/{1..4}_WXGA_Color.jpg` inside `displaysettings.appx`, a zip). Needed only by the Settings colour-profile page of the 19.1 patch set (`patches/packages_apps_Settings/`); they are written to `extract/out/` and `patches/apply.sh` copies them into the Settings tree. | Same phone and build. The package is on the `PROGRAMS` partition, `CommonFiles/Xaps/displaysettings.appx`. | `--lumia` (also a folder or the mounted `PROGRAMS` partition) |
| `widevine-patched` | 2 | 4.5 MB | `vendor/{lib,lib64}/mediadrm/libwvdrmengine.so` (bullhead, above) with one same-length string changed in `.dynstr` (`libprotobuf-cpp-lite.so` to `libprotobuf-cpp-lv29.so`), so the Oreo Widevine plugin loads its own protobuf-lite 3.0 copy (`drm/prebuilt/vendor/lib*/libprotobuf-cpp-lv29.so`, shipped, from AOSP VNDK v29). Same recipe as `drm/patch_widevine.py`; the script refuses any input whose hash is not the pristine one. Written to `device/msft/talkman/drm/prebuilt/vendor/lib*/mediadrm/`. | same as `bullhead` | produced by `--bullhead` |
| `vendor-tree` | 13 | 80 KB | Our own makefiles of `vendor/msft/talkman/` (`Android.mk`, `talkman-*.mk` including `talkman-lumiacamera.mk` that copies the camera-app assets to `/vendor/etc/lumiacamera/`, `BoardConfigVendor.mk`, `modem-firmware-files.txt`) and the two chromatix wrapper sources `talkman_{cpp,ltm}_chromatix.c` with their `*_data.S`. No blobs: the `.S` files pull the Clark chromatix block in at build time with `.incbin` from the extracted `proprietary/vendor/lib/libchromatix_mot_imx230_*.so`. Original code, published in `extract/vendor-tree/`. | this repository | always (copied to `vendor/msft/talkman/`) |
| `wifi` + `generated` | 3 | 0.7 MB | `qwlan30.bin`, `otp30.bin` cut from the public linux-firmware file `ath10k/QCA6174/hw3.0/firmware-6.bin`; `wlan-firmware-provenance.json` is written from it. | `firmware-6.bin` SHA-256 `04d3bad5efa3f9fbe3ba53fd3e25fa9b0585ed227eea8111303b4e08861f979d` (firmware version `WLAN.RM.4.4.1-00309-`). The file is kept in this repository (`wifi/firmware-reference/`, with its licence) and used by default. | none (`--wifi` for another copy) |
| `stale` | 2 | 6 KB | `etc/camera/mot_imx230_chromatix.xml` and `msm8992_camera.xml` in the vendor tree. They are our own text files, and `camera/Android.mk` already installs them from `camera/`. Not needed; ignored by the check. | - | - |
| `ims-derived` | 5 | 1.1 MB | Patched IMS video libraries and the ported IMS app. See "IMS" below. | input hashes in `ims/*-report.md` | `--bullhead`, then manual step |
| `camera-modified` | 12 | 1.5 MB | Clark camera libraries that the camera work changed after copying (sizes differ from the donor): `mm-qcamera-daemon`, `libmmcamera2_{iface,isp,q3a_core,sensor,stats}_modules`, `libmmcamera_isp_{color_correct40,demux40,gamma44,linearization40,mesh_rolloff44}`, `libmmcamera_mot_imx230`. | Clark commit above, then `patchers/<name>.py` (hash-checked recipe, no Clark bytes stored) | produced by `--clark` |
| `unknown` | 6 | 0.3 MB | Four de-odexed Qualcomm apps (`CNEService`, `atfwd`, `qcrilmsgtunnel`, `datastatusnotification`) and two `libtime_genoff.so` (32/64 bit). They came from the earlier unofficial talkman ROM zip; the upstream build was not identified. | bundled in `extract/bundled/` (owner decision 10.12.2026) | shipped with origin note |

## Lumia 950 files (group `lumia`)

All are read from your own phone. Names are searched recursively, so the folder layout
does not matter.

| Needed on the phone | Used for | Result files |
|---|---|---|
| `modem.img` of the community Android installer (`installer\DATA\modem.img`, FAT16, 70 MiB), or the folder `image\` taken out of it | modem and MBA firmware | `vendor/firmware/modem.mdt`, `modem.b00..b22` (19), `mba.b00` |
| `Windows\System32\qcadsp8992.mbn`, `qccpe8992.mbn`, `qcvss8994.mbn` | ADSP, CPE (listen), Venus (video) firmware. The ELF is cut into `.mdt` and `.bNN` pieces by `winfw.py`. | `adsp.*` (15), `cpe.*` (14), `venus.*` (5) in `vendor/firmware/` |
| `Windows\System32\qcdsp1v28992.mbn` | MBA/DSP image | `qcdsp1v28992.mbn`, `mba.mbn` |
| `Windows\System32\*_cal_8994.acdb` (8 files) | audio calibration | `etc/acdbdata/*.acdb` |
| `Windows\System32\Drivers\Data.msc`, `SynaFWVendor1.img`, `rampatch_tlv_3.2.tlv`, `nvm_tlv_3.2.bin` | touch firmware, Bluetooth firmware | `Data.msc`, `SynaFWVendor1.img`, `btfw32.tlv`, `btnv32.bin` |
| `Windows\System32\Drivers\104541*.dcc` | DCC camera files that hold the OIS (optical stabiliser) firmware in block 17 | the four `bu242*.kar` files |
| `Windows\System32\Drivers\0AEACA05.dcc`, `0A214000.dcc` | Windows camera tuning (rear, front) | `vendor/etc/camera/windows-rear.dcc`, `windows-front.dcc` |
| `0AEACA05.dcc` again, and `104541*.dcc` (see OIS row) | "factory FE9D" camera settings read by the original-code AEC bracketing and the ARC analyzer | `etc/camera/windows-factory-rear.bin` (bytes 169752..172461 of `0AEACA05.dcc`) and `windows-factory-front.bin` (bytes 211685..214676 of `10454104.dcc`, or the same block of `10454105.dcc`) |
| `CommonFiles\Xaps\displaysettings.appx` (partition `PROGRAMS`) | pictures of the Windows colour-profile page | `extract/out/lumia_color_preview_{1..4}.jpg` |
| `Windows\System32\Drivers\qccamcore8992.sys`, `Windows\System32\Icaros.dll`, `msvcr120.dll` | memory-mapped copies used by the camera code | `windows-iq-mapped.bin`, `windows-icaros-mapped.bin`, `windows-crt-mapped.bin` |
| `Windows\Fonts\segoeui.ttf`, `segoeuil.ttf`, `segoeuisl.ttf`, `seguisb.ttf`, `segoeuib.ttf`, `seguibl.ttf`, `segmdl2.ttf` | fonts of the camera app (Aparat Lumia), copied unchanged | `vendor/etc/lumiacamera/fonts/` |
| `Windows\Media\shutter.wav`, `shutterstart.wav`, `shutterstop.wav`, `videostart.wav`, `videostop.wav`, `aflock.wav` | camera sounds of the camera app, copied unchanged | `vendor/etc/lumiacamera/sounds/win_*.wav` (`win_` prefix added) |
| `Microsoft.WindowsCamera.appxbundle` (partition `PROGRAMS`, `CommonFiles\Xaps`; a zip of `.appx` zips): `Assets/Icons/CamMDL2.ttf`, `jit_moments.png`, `jit_rich_capture.png` | icon font and two first-use icons of the camera app, copied unchanged | `vendor/etc/lumiacamera/fonts/CamMDL2.ttf`, `icons/win_jit_{moments,rich_capture}.png` |
| `Windows\System32\Drivers\qccamrearsensor_primarySMIApp8992.sys`, `qccamfrontsensor_secondarySMIApp8992.sys` | the base gamma curves (`camera/windows_gamma/windows_base_gamma_data.h`, Chromatix block at 0x502f8, 512 to 256 sample smoothing as in the driver) and the exposure/gain axis (`camera/windows_aec/tone_axis.h`, 394 rows) | C headers written into the device tree by `extract/wintables.py` |
| `Windows\System32\Drivers\qccamcore8992.sys` (again) | the seven static local-tone-mapping banks (MC, SC, SS, MS, spatial mask, 3x3 and 1x1 weights; `camera/windows_gamma/windows_ltm_luts.h`) | C header written by `wintables.py` |
| `qccamrearsensor_primarySMIApp8992.sys` (again) | the six-region CPP ASF 9x9 and WNR rows the driver returns for command 0x72 (block at file offset 0x47aa8, 0x884c bytes) | `vendor/msft/talkman/talkman_cpp_re16_data.h`, written by `wintables.py` |
| `0AEACA05.dcc` (again) | 16 + 4 IMX230 PDAF readout/mode register values of block 0x0000 (`camera/sensors/imx230_long_exposure/pdaf_dcc_regs.h`) | C header written by `wintables.py` |
| `Windows\System32\qcadsp8992.mbn` (again) | the motion sensor DMP program (step counter, off by default): the 7165 bytes at file offset 10625800, cut out unchanged | `vendor/etc/sensors/talkman-icm-dmp3.bin` |
| `Windows\System32\Drivers\ColorData.bin` | generic data of this panel model for the Windows colour pipeline: fit, covariance and grey ramp (no data of a single phone) | `vendor/etc/lumia_colour_prior.bin`, written by `wintables.py` |
| `0A214000.dcc` (again) | the 805 + 8 x 49 register writes of the Ducati front sensor (`camera/sensors/ducati/ducati_dcc_tables.h`) | C header written by `wintables.py` |
| `qccamcore8992.sys`, `0AEACA05.dcc` and `0A214001.dcc` (in `Windows\System32\Drivers`) | six-gain CPP ASF 9x9, WNR and TNR rows of both cameras, computed by the original AutoTuner and converted to the Clark layout (`vendor/msft/talkman/talkman_cpp_n1_data.h`) | C header written by `extract/wingen.py` (needs `unicorn`) |
| the same three files (again) | a second set of the WNR and TNR rows with other gain knots, for `re16.cppknots=1` (`vendor/msft/talkman/talkman_cpp_n1_knots_data.h`) | `wingen.py` (needs `unicorn`) |
| `qccamcore8992.sys`, `qccamrearsensor_primarySMIApp8992.sys` (again) | the ASF 9x9 filter the Windows CPP packer uses when the total scale is below 0.7, and the tuned filters it replaces, for `re16.asfds=1` (`camera/eis/talkman_asf_ds_data.h`) | C header written by `wintables.py` |
| `qccamcore8992.sys`, `0AEACA05.dcc` | the 376-byte demosaic block of `Demosaic_s4` (`vendor/msft/talkman/talkman_isp_demosaic_data.h`) | `wingen.py` (needs `unicorn`) |
| `Windows\System32\Icaros.dll` | the first 68 entries of the saturation LUT built by 0x1013c0cc (`camera/QCamera2/HAL3/talkman_yboost_curve.h`) | `wingen.py` (needs `unicorn`) |
| `Windows\System32\nxppn547fw.dat` (34590 bytes) | NXP PN547 NFC firmware download image. Written as the C array the NFC library `libpn547_fw.so` is built from (`winfw.pn547_c_array`, text reproduced byte for byte). | `@device/nfc/src/libpn547_fw.c` |

`--fwrepo` accepts a checkout of `Android4Lumia950/firmware-microsoft-talkman` (branch `main`,
commit `e9e9fac86db9dfd0a1992062987cfcbfd92403c7`). It holds the same Windows `.mbn`, `.acdb`,
`Data.msc`, `SynaFWVendor1.img`, `rampatch`/`nvm` files, so it can replace the first rows of
this table when you do not want to dump a phone. That repository is already pulled by
`lineage.dependencies` (path `firmware/microsoft/talkman`).

The Windows files for `qccamcore8992.sys` (`windows-iq-mapped.bin`) were reproduced and
compared byte for byte. `Icaros.dll` and `msvcr120.dll` mapping follows the same code but
could not be re-checked here because the dump was not available; the hash check at the end
tells you.

## IMS (group `ims-derived`)

* `ims/prebuilt/vendor/{lib,lib64}/lib-imsvt.so` and `libimsmedia_jni.so`: bullhead libraries with a
  few patched constants. `extract-all.sh` runs the existing `ims/patch_video_blobs.py`
  after `--bullhead`. Done automatically; result is checked by hash.
* `ims/prebuilt/ims.apk`: the bullhead `vendor/app/ims/ims.apk` (SHA-256
  `528f9d913aa5ca70cf8c64265ead893990d43fc41b8b386ffb6e6fbc4670936f`) ported to Android 12L by
  `ims/port_ims_apk.py`. That script needs the framework jars of a finished build and the
  smali tools. `extract-all.sh --bullhead` saves the input apk as
  `extract/out/ims-input/ims.apk`. After your first build, port it (see `docs/EXTRACT.md`,
  "IMS app"). The expected output hash is in the manifest.

## Why these files cannot be shipped

They are Qualcomm, Microsoft/Nokia, Motorola, LG and Google property. Public mirrors exist
on code-hosting sites, but that does not give anyone the right to copy them again, and a
mirror can vanish. The Windows files are in addition copied out of your own phone image.
The project therefore ships only scripts, hashes and tiny byte-patches (offsets and values,
no vendor code).

## Per-unit data (never extracted at build time)

Camera NVM/OTP (lens-shading, white balance, autofocus calibration), the display factory
calibration (`linearDispCalProd.bin` from the phone's DPP partition) and the modem EFS/NV data
are different in every phone. The ROM reads them from the phone at runtime and no script here
copies them.

`etc/camera/windows-factory-{front,rear}.bin` were once treated as per-unit data. They are not:
each is a verbatim block of a Windows `.dcc` file (rear: `0AEACA05.dcc` at 169752, 2709 bytes;
front: `10454104.dcc` at 211685, 2991 bytes), the serialized "FE9D" factory settings that the
Windows camera stack imports. Every phone with the same Windows build holds the same bytes.
They are read by `camera/windows_aec/original_aec_engine.h` (the AEC bracketing tuning; a
missing file only skips the import) and passed to `talkman-icaros-analyzer` by
`camera/windows_arc/talkman_icarosd.c`. `extract-all.sh` therefore cuts them out of your own
phone's `.dcc` files and checks the hash like any other file; they are not published.

## Known gaps (honest list)

1. `camera-modified` (12 files): produced from pristine Clark by `extract/patchers/` (each patcher
   checks the input and output SHA-256). Recipes are generated (`patchers/make_patch.py`); they hold
   only new ELF tables, short names, our own hook code and small edits (longest literal run 229
   bytes). Seven of them are LIEF relayouts of the Clark library whose exact bytes depend on the
   original maintainer build; if the camera work changes one of these files again, regenerate its
   patcher and the manifest hash together.
2. `unknown` (6 files): origin not identified; shipped in `extract/bundled/` with an origin note
   (owner decision, 10.12.2026). See `bundled/README.md`.
3. `community` (14 files): upstream build of these is undocumented; the repository could be
   removed or have licence limits. Keep a copy of the pinned commit.
4. `lumia`, modem set: taken from the community installer's `modem.img`; direct extraction
   from the phone's own partitions was not verified by the project.
5. `windows-iq-mapped.bin`, `windows-icaros-mapped.bin`, `windows-crt-mapped.bin`: all three verified byte for
   byte from a full RM-1104 phone dump (MainOS partition, 10.12.2026). `msvcr120.dll` is stored with Windows
   "system compression" (WOF); `wof.py` decompresses it, and `winfw.pe_rebase` applies its relocations for
   load address 0x40000000, which is how the camera tools expect it.
6. Everything added on 11.12.2026 (camera-app fonts, sounds and icons, `nxppn547fw.dat`, the four camera
   table headers, the two `.lcm` tables) was run end to end against the full RM-1104 dump (`--lumia` with the
   MainOS partition image): all rows came out with the manifest hash. The two `.lcm` tables are computed
   by `lcmgen.py` (Unicorn); the reference outputs of the maintainers are byte-identical.
7. Disk-image input to `--lumia` (FFU, whole-disk image) is not read directly; give a folder
   or a NTFS/FAT partition image (see guide).
