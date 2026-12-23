# Get the proprietary files for the Lumia 950 (talkman) build

This guide is for you if you want to build LineageOS for the Lumia 950 yourself.
The build needs about 550 files that we are **not allowed to publish**. You collect them
from sources you get yourself. One script puts them in the right place and checks them.

Polish version: [EXTRACT.pl.md](EXTRACT.pl.md). Technical table of origins: [../extract/sources.md](../extract/sources.md).

You need to follow four steps. Plan about one hour, most of it waiting for downloads.

---

## What you need

A Linux PC (or Windows with WSL). About 10 GB of free disk space.

| Item | What it is | Where |
|---|---|---|
| Python 3.8 or newer | runs the script | your package manager (`python3`) |
| 7-Zip (`7z`) | opens disk images | package `p7zip` / `7zip` (https://www.7-zip.org) |
| git | downloads the Clark files | package `git` |
| **Source A: Nexus 5X factory image** | Qualcomm files (modem software, GPS, graphics, ...) | https://developers.google.com/android/images (Nexus 5X, `8.1.0 (OPM3, Jan 2018)`) |
| **Source B: Moto X Style files ("clark")** | camera libraries, thermal manager | GitHub `TheMuppets/proprietary_vendor_motorola` |
| **Source C: your own Lumia 950** | modem, audio, camera and touch firmware, Windows fonts and sounds, NFC firmware | your phone, RM-1104 |
| Source D (small): community talkman vendor repo | 14 extra files | GitHub `Android4Lumia950/android_vendor_msft_talkman` |
| Python package `unicorn` | computes two camera colour tables and three camera headers | `python3 -m pip install --target extract/.pylib unicorn` (once, step 1.5) |

You can start with any one source. The script tells you what is still missing.

---

## Step 1. Get each source

### 1.1 Nexus 5X factory image (source A)

1. Open https://developers.google.com/android/images
2. Find **Nexus 5X (bullhead)**, version **8.1.0 (OPM3.171019.014, Jan 2018)**.
3. Read the licence on that page. Click **Link** and save the zip (about 1 GB).
   The file name is `bullhead-opm3.171019.014-factory-79f53247.zip`.
4. Check the file is correct. Run:

```
sha256sum bullhead-opm3.171019.014-factory-79f53247.zip
```

The line must start with `79f532473db66f4a494229198d967601e104a4a2f7acbfa246ce512c43926f29`.
Do **not** unpack the zip. The script reads it as it is.

### 1.2 Clark files (source B)

This downloads only the folder `clark` of one exact version.

```
git clone --filter=blob:none --no-checkout https://github.com/TheMuppets/proprietary_vendor_motorola.git
```

```
cd proprietary_vendor_motorola
git checkout e7d7ee73da86b24f2cf626fc7438491bb7dc15b2 -- clark
cd ..
```

(This is the `lineage-17.1` branch. The exact commit matters: other versions have other hashes.)

### 1.3 Files from your Lumia 950 (source C)

You need a copy of the Windows 10 Mobile files of **your own phone**. The model must be
the **RM-1104** (single SIM). Other models contain other files, and the script will refuse them.

Do **not** change anything on the phone. You only read from it.

**Method 1: mass storage mode (what the maintainers did).**

1. On a Windows PC, install **WPinternals** (https://github.com/ReneLergner/WPinternals).
2. Connect the phone with USB. Start WPinternals.
3. Follow the tool: it can unlock the bootloader and switch the phone to **Mass Storage Mode**.
   (Unlocking changes the phone. Do it only if you accept that. Back up first.)
4. The PC shows several new drives. The big one is called **MainOS**
   (it is called **Windows** if the phone already runs Windows on ARM).
5. Choose how to give the files to the script:
   * **On Linux**, plug the phone in and mount the big partition read-only. Find it first:

```
lsblk -o NAME,SIZE,PARTLABEL
```

```
sudo mkdir -p /mnt/mainos
sudo mount -o ro /dev/sdX37 /mnt/mainos
```

   Replace `sdX37` with the partition that shows `MainOS` (it was number 37 on RM-1104).
   Then use `--lumia /mnt/mainos` in step 2. The phone has one more partition, **PROGRAMS**.
   It holds the Windows Camera app and the Settings app. Mount it the same way
   (`/mnt/programs`) and give it as a second `--lumia /mnt/programs`.
   * **On Windows**, copy the files listed in [../extract/sources.md](../extract/sources.md)
     (table "Lumia 950 files") from `Windows\System32`, `Windows\System32\Drivers`, `Windows\Fonts`
     and `Windows\Media`, plus the two packages from `PROGRAMS\CommonFiles\Xaps`, into
     one new folder, for example `lumia-files`. Put that folder on your Linux PC.
     The folders inside do not matter. Only the file names matter.

**No Windows on the phone any more?** Download the original software with Microsoft's
**Windows Device Recovery Tool** (it saves an `.ffu` file), restore the phone with it, and then
use method 1. The `.ffu` file itself is not read by our script.

**The modem file.** The modem and MBA firmware are in `modem.img` (70 MiB) from the community
Android installer for the Lumia 950 (folder `installer\DATA\`; see [INSTALL.md](INSTALL.md)).
Keep the file. You give it to the script as a second `--lumia`.

**Shortcut without a phone dump (only for the Windows firmware part).** The public repository
`firmware-microsoft-talkman` holds the same audio, DSP and touch files. Clone it and pass it
with `--fwrepo`:

```
git clone https://github.com/Android4Lumia950/firmware-microsoft-talkman.git
```

(The camera `.dcc` files and the modem are not in it. You still need the phone for those.)

### 1.4 Community vendor repo (source D)

```
git clone --branch lineage-18.1-julian https://github.com/Android4Lumia950/android_vendor_msft_talkman.git
```

### 1.5 The two small extras

* **Wi-Fi firmware:** nothing to do. The one public file that is needed
  (`linux-firmware`, `ath10k/QCA6174/hw3.0/firmware-6.bin`) is already in this repository
  (`wifi/firmware-reference/`) and the script uses it by itself.
* **Python package `unicorn`:** the two camera colour tables (`windows-*-color.lcm`) are computed
  on your PC from your phone's files, and so are four headers of the camera code (`talkman_cpp_n1_data.h`,
  `talkman_cpp_n1_knots_data.h`, `talkman_isp_demosaic_data.h`, `talkman_yboost_curve.h`), without which the ROM does not build. (`talkman_asf_ds_data.h` is optional: without it
  `re16.asfds` does nothing.) This needs
  `unicorn` (a CPU emulator). Install it once:

```
python3 -m pip install --target extract/.pylib unicorn
```

(Without it everything else still works. The script tells you that only the two tables are missing.)

---

## Step 2. Run one command

Go to the device folder, then run the script. Every source is optional. Use the ones you have.

```
cd device/msft/talkman
```

```
./extract/extract-all.sh \
    --bullhead  ~/Downloads/bullhead-opm3.171019.014-factory-79f53247.zip \
    --clark     ~/proprietary_vendor_motorola \
    --lumia     /mnt/mainos \
    --lumia     /mnt/programs \
    --lumia     ~/installer/DATA/modem.img \
    --community ~/android_vendor_msft_talkman
```

The script:

* copies each file to `vendor/msft/talkman/proprietary/` (the place the build looks in),
* checks every file against `extract/sha256-manifest.txt`,
* installs only files whose hash is correct,
* copies our own makefiles (`extract/vendor-tree/`, no blobs) to `vendor/msft/talkman/`, so the
  whole `vendor/msft/talkman` tree can be recreated from this repository plus your sources,
* builds the patched Widevine plugin (`drm/prebuilt/vendor/lib*/mediadrm/libwvdrmengine.so`)
  from the Nexus 5X file when you give `--bullhead`,
* cuts `windows-factory-{rear,front}.bin` out of your phone's camera `.dcc` files and, if the
  `PROGRAMS` partition (`CommonFiles\Xaps\displaysettings.appx`) is among the `--lumia`
  sources, the four colour-profile pictures into `extract/out/` (used by `patches/apply.sh`),
* copies the Segoe fonts, the camera sounds and two icons that the camera app shows (from
  `Windows\Fonts`, `Windows\Media` and the Windows Camera package on `PROGRAMS`) to
  `vendor/msft/talkman/proprietary/vendor/etc/lumiacamera/`; the ROM installs them as
  `/vendor/etc/lumiacamera/`,
* makes the display calibration file `vendor/etc/lumia_colour_prior.bin` from
  `Windows\System32\Drivers\ColorData.bin` (used by the optional Windows colour pipeline),
* computes the two camera colour tables `camera/windows_color/windows-{rear,front}-color.lcm`
  (about two minutes; needs `unicorn`, step 1.5),
* writes the NFC chip firmware source `nfc/src/libpn547_fw.c` from `Windows\System32\nxppn547fw.dat`,
  four small camera tables (C headers) from your phone's camera drivers and tuning file, and takes
  `wifi/WCNSS_cfg.dat` from the Nexus 5X image. These generated files are written into the device
  tree and are ignored by git (list: the "Generated by extract-all.sh" block of `.gitignore`),
* can be run again at any time. Files that are already right are skipped.

It needs about 4 GB of temporary space for the Nexus image (inside `extract/.work`, deleted at the end).
To only check what you already have, add `--verify-only`:

```
./extract/extract-all.sh --verify-only
```

---

## Step 3. Read the result

At the end you see a table. Each line is one group of files.

```
group                 OK  WRONG MISSING   source to supply
bullhead             257      0      0
clark                138      0      0
lumia                 78      0      0
...
```

| Word | Meaning | What to do |
|---|---|---|
| **OK** | file is there and the hash is right | nothing |
| **MISSING** | file is not there | run again with the source named on the right |
| **WRONG** | a file is there but it is not the expected one | delete it and run again, or see Troubleshooting |
| **REFUSED** | the script found the file in your source, but it is a different version | get the exact version from step 1 |

The last line says what to do next. The full list of problems is saved in `extract/last-report.txt`.

The script ends with one of these codes: `0` all files OK, `2` something is missing that the
script can produce (run it again with more sources), `3` everything it can produce is OK, but a
few files (listed as `camera-modified` and `unknown`) still need manual work, see
[../extract/sources.md](../extract/sources.md), "Known gaps".

### The IMS app (one extra command, later)

The phone-call-over-LTE app (`ims.apk`) must be converted for Android 12L. This needs a built
framework, so it can only be done after your first build has made the framework jars. The script
has already saved the input file as `extract/out/ims-input/ims.apk`. After the first build run:

```
IMS_APK_INPUT=$PWD/extract/out/ims-input/ims.apk python3 -I ims/port_ims_apk.py
```

(`IMS_APK_INPUT` needs a one-line change in `port_ims_apk.py`, proposed by the maintainers in
`patches/`. Until it is applied, copy the file to `downloads/bullhead-opm3/ims/ims.apk`, in the folder
one level above your source root.) Then run
`./extract/extract-all.sh --verify-only` again. The `ims-derived` line should be all OK.

### What is NOT extracted

Every Lumia 950 has its own camera calibration (lens shading, white balance, autofocus, the NVM/OTP chip
data), its own display factory calibration (DPP) and its own modem calibration. The ROM reads these from **your phone at run time**.
They are never copied, never stored in this tree and never published. You do not need to do anything.

---

## Troubleshooting

**`7z: command not found` / "7z is needed"**
Install 7-Zip (`sudo apt install p7zip-full`, `sudo pacman -S 7zip`, `sudo dnf install p7zip`).

**`the factory zip is not bullhead-opm3.171019.014`**
You downloaded another Nexus 5X version. Download exactly `OPM3.171019.014`.

**`REFUSED ... wrong version of the source`**
The hash of the file in your source is not the expected one. For Clark, run the `git checkout e7d7ee73... -- clark` line of step 1.2 again.
For the Nexus image, download exactly `OPM3.171019.014`.

**`WRONG`/`REFUSED` for many `lumia` files**
Your phone model or Windows build differs from the maintainers' RM-1104 build 10586. The
files are not interchangeable. Camera `.dcc`, OIS and the `*-mapped.bin` files are the most sensitive.

**`lcm: the Python package "unicorn" is missing`**
Run `python3 -m pip install --target extract/.pylib unicorn` (step 1.5) and start the script again.
The two colour tables and the three generated camera headers (required for the build) need it.

**`MISSING ... windows-icaros-mapped.bin` or `windows-crt-mapped.bin`**
The script did not find `Icaros.dll` or `msvcr120.dll`. They are in `Windows\System32`. Add that folder with `--lumia`.

`msvcr120.dll` is stored compressed by Windows. If you copied it with 7-Zip on Linux, keep the extra file
`msvcr120.dll:WofCompressedData` next to it: the script unpacks it for you. A copy made on Windows is already unpacked.

**`No space left on device`**
`--bullhead` needs about 4 GB in `extract/.work`. Use `--work /big/disk/tmp`.

**`error: ... not a git repository` when cloning Clark**
Use the exact lines of step 1.2. Do not add `--depth 1`; the commit is older than the branch tip.

**The phone does not appear as a drive**
Use a good USB cable, another USB port, and check that WPinternals reports "Mass Storage Mode".
On Linux run `dmesg | tail` after plugging it in.

**The script says `Not finished` but I gave all sources**
Look at the `Problems` list. If it only lists `camera-modified` or `unknown`, that is the known gap
(exit code `3`), not your mistake.

**Where is the full log?** `extract/last-report.txt`. Use `--keep-work` to keep the scratch folder.

---

## FAQ

**Why can't you just ship these files?**
They belong to Qualcomm, Microsoft/Nokia, Motorola, LG and Google. We have no licence to
give them to anyone. Some of them were copied out of a phone, which makes it even clearer.
What we may publish are our scripts and the SHA-256 list. A hash cannot be turned back into a file.

**Is this safe for my phone?**
The script only reads your sources and writes into the build tree. Step 1.3 (unlocking and
mass storage) is the only step that touches the phone. Back up first and do it at your own risk.

**Do I need all sources?**
For a complete build, yes. You can start with one source and add the others later.

**Why a hash list?**
So you know the files are the right ones. A wrong version of one library can make the
phone fail to boot or the camera to crash, and the error would be hard to find.

**Can I use another Android version of the Nexus image?**
No. The files must be byte for byte the same.

**Can the script destroy my files?**
It writes only inside `vendor/msft/talkman/proprietary/`, `ims/prebuilt/`, `extract/` and the generated
files of the device tree (the ones marked `@device/` in `extract/sha256-manifest.txt`).
Existing correct files are not touched.
