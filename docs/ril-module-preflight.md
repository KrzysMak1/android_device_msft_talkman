# Check the selected RIL helper declarations

From the Android source root, run:

```sh
python3 device/msft/talkman/tools/check-ril-module-declarations.py
```

`device.mk` requests `libcityman_ds_target` and `libcityman_ril_init`. When the kernel tree has no `tools/cityman-ril`, `libshims/Android.mk` builds empty libraries with those names (reasons in `libshims/cityman_ril_stub.c`), so this check is only needed when you expect the kernel tree to provide them. `cityman-uim-bootstrap` is replaced by `talkman-uim-activate` (`telephony/`), and `cityman-ims-profile` is no longer requested.

The check below still looks for all four donor declarations. Their documented producer is `kernel/mmo/msm8994/tools/cityman-ril/Android.mk`. The [original donor recipe](https://github.com/giannoccarol/android_kernel_mmo_msm8994/blob/a3430f80e11f41798b5431f201d0c4d0389adfe1/tools/cityman-ril/Android.mk) declares two shared libraries and two executables. The [Talkman kernel snapshot](https://github.com/KrzysMak1/android_kernel_mmo_msm8994/tree/8acdafb525f38e5f7d60f9faf6bdc116049c174f/tools) does not contain this directory.

A failure means the expected literal declarations were not verified at this path, not that no alternative provider could exist. Review the intended Talkman source dependency before relying on these packages. Success checks declarations only; it does not demonstrate a build, modem startup, data, or calls. This command neither evaluates Make nor installs or runs helpers. It is not part of setup or boot.
