# Check current Talkman radio package declarations

For an already selected Talkman lunch product, save its **evaluated** package names and check the same source checkout:

```sh
pkglist=$(mktemp) && \
build/soong/soong_ui.bash --dumpvar-mode PRODUCT_PACKAGES > "$pkglist" && \
python3 device/msft/talkman/tools/check-talkman-radio-packages.py \
    --packages "$pkglist"
```

Run from the Android source root with Python 3.9+. Use `--device` and `--kernel` to supply other checkout paths. The script only reads a package list and checks small reviewed files or their presence. It does not evaluate Make/Soong, inspect the activation code, fetch files, or run vendor or device code. Make sure the list is current: it contains no product/revision provenance of its own. If lunch or `--dumpvar-mode` fails, there is no evaluated product result. A host Make snapshot of `device.mk` covers only that file's selections, not the complete release product.

Scope is the five current/historical helper names in the supplied base `PRODUCT_PACKAGES`, not variant-specific additions, transitive dependencies or the radio stack. At `eefcf5c5`, the local helper has a **source declaration**; its behavior is not assessed. With no donor recipe in the checked-out kernel, the two selected libraries are **empty stand-ins**, not working implementations. The two retired names are **not selected** by the device. A present donor recipe or changed rule is **unknown** pending independent review; a missing reviewed file is **missing input at the expected location**, not proof of no other provider anywhere. Recipe/stand-in fingerprints deliberately stop the check from assuming an unreviewed revision behaves the same way.

Exit 0: the selected tracked names have reviewed local declarations, which may be empty. Exit 1: a selected name lacks expected input or its declaration needs review. Exit 2: unusable input, I/O error, or no tracked names selected. None is a Soong build, image or functional qualification. Runtime remains `NOT_VERIFIED` even on exit 0. This diagnostic is optional and is not invoked during build or boot.

## Historical donor-only check
From the Android source root, run:

```sh
python3 device/msft/talkman/tools/check-ril-module-declarations.py
```

`device.mk` requests `libcityman_ds_target` and `libcityman_ril_init`. When the kernel tree has no `tools/cityman-ril`, `libshims/Android.mk` builds empty libraries with those names (reasons in `libshims/cityman_ril_stub.c`), so this check is only needed when you expect the kernel tree to provide them. `cityman-uim-bootstrap` is replaced by `talkman-uim-activate` (`telephony/`), and `cityman-ims-profile` is no longer requested.

The check below still looks for all four donor declarations. Their documented producer is `kernel/mmo/msm8994/tools/cityman-ril/Android.mk`. The [original donor recipe](https://github.com/giannoccarol/android_kernel_mmo_msm8994/blob/a3430f80e11f41798b5431f201d0c4d0389adfe1/tools/cityman-ril/Android.mk) declares two shared libraries and two executables. The [Talkman kernel snapshot](https://github.com/KrzysMak1/android_kernel_mmo_msm8994/tree/8acdafb525f38e5f7d60f9faf6bdc116049c174f/tools) does not contain this directory.

A failure means the expected literal declarations were not verified at this path, not that no alternative provider could exist. Review the intended Talkman source dependency before relying on these packages. Success checks declarations only; it does not demonstrate a build, modem startup, data, or calls. This command neither evaluates Make nor installs or runs helpers. It is not part of setup or boot.
