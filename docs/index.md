# LineageOS 19.1 for the Lumia 950 (talkman) - work in progress

Device tree for the Microsoft Lumia 950 (`talkman`, RM-1104, board 4VM_08r, MSM8992) running
LineageOS 19.1 (Android 12L). Branch `lineage-19.1` of
https://github.com/KrzysMak1/android_device_msft_talkman.

**Status: work in progress. No release, no public ROM zip, tested on one RM-1104.** Back up your
phone before you try anything. This is not an official LineageOS product.

| Page | What it is |
|---|---|
| [README](../README.md) | Purpose, what works and what does not, how to build |
| [Install guide (19.1, WIP)](INSTALL.md) | What you need and the outline of an install |
| [Extracting the proprietary files](EXTRACT.md) ([PL](EXTRACT.pl.md)) | No blobs are shipped; one script collects and checks them |
| [AOSP patches](../patches/README.md) | Changes to `frameworks/base`, `hardware/qcom/*`, `system/netd`, ... as patch series |
| [Credits and licences](../CREDITS.md) | Every source, author and licence |
| [Changes](../changes.md) | Tree description (written for 18.1, still describes most hardware work) |
| [Camera ident notes](CAMERA-IDENT.md) | CCI notes: rear IMX230 write 0x20 / chip 0x0230; front module 0x2140 / die 0x03BB |
| [Install procedure for 18.1 (historical)](INSTALL-18.1-historical.md) | One RM-1104 install of the 18.1 build: boot flow, partitions, failures |

Related repositories: `android_kernel_mmo_msm8994` (kernel, branch `lineage-19.1`) and
`talkman_camera_app` ("Aparat Lumia", Open Camera fork), both under https://github.com/KrzysMak1.

Do not download or share a ROM zip from this page: none is published, and a built zip contains
proprietary files.
