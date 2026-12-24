# LineageOS 19.1 platform source checkpoint (metadata only)

The official LineageOS 19.1 source branch was inspected on 2026-12-24.
The [upstream manifest](https://github.com/LineageOS/android/blob/cbe1696822ac0165e00c64b89af3dc3190204893/default.xml)
selects LineageOS branch `lineage-19.1` for its platform forks and the
specified AOSP tag for AOSP projects. The [official build/make configuration](https://github.com/LineageOS/android_build/blob/ec4184bcd771e59d3d108115507587444697be38/core/version_defaults.mk)
contains the literal platform SPL `2025-03-05`. Other source branches have
later commits. Neither a newer source commit date nor a label alone proves
coverage of a later Android Security Bulletin.

This device's `docs/local_manifest.xml` tracks the official platform branch;
it adds device-specific repositories, but does not replace the six projects
below. `patches/BASES.txt` records the commits used to prepare the device's
compatibility patches, not active source pins in the owner's ROM checkout.
The actual locally resolved manifest and built image still need verification.

## Offline comparison

On the owner's actual ROM checkout, locally export its effective pinned
manifest (keep this file private, since it can include private remotes):

```sh
repo manifest -r -o local-manifest.xml
python3 device/msft/talkman/tools/security/platform_checkout.py local-manifest.xml \
  --version-defaults build/make/core/version_defaults.mk
```

If the export uses the official relative GitHub fetch `..`, and you have
independently verified that the actual manifest origin is
`https://github.com/LineageOS/android[.git]`, add
`--confirmed-official-manifest-origin`. Otherwise relative remote identity
remains unknown. Do not pass an unverified origin merely to obtain an EXACT
result. The tool does not print raw manifest URLs, input paths or arbitrary
source revisions.

Only six representative upstream projects are compared: build/make,
frameworks/base, frameworks/av, bionic, system/core and vendor/lineage.

- **EXACT**: expected project name, verified remote identity, and exact
  observed snapshot commit all match.
- **DIFFERENT**: repository or resolved revision differs. It may be newer,
  older or a separate maintained source; this is not a security verdict.
- **UNKNOWN**: not enough unambiguous resolved metadata to compare.

`local_literal_declared_spl` is only a single literal from the supplied make
file, not the effective image property or patch coverage. Compare the actual
build and its platform, boot and vendor SPL separately. Upstream maintenance
should be integrated by syncing the vetted source branch in a separate
owner checkout and rechecking the existing Talkman patches and full build;
do not overwrite locally modified work or change SPL strings to a newer date
without the actual verified coverage. This tool performs no sync, patching,
network access, source scan, or device operation.

The Linux 3.10 kernel, device-specific vendor libraries and closed firmware
have independent maintenance constraints. The official [LineageOS FAQ](https://wiki.lineageos.org/faq/)
and [Android Security Bulletins](https://source.android.com/docs/security/bulletin/asb-overview)
describe these distinct layers. A representative platform checkpoint cannot
certify the full ROM or the safety of a device running it. The snapshot is a
point-in-time comparison, not a forever-current update inventory.

Host-only checks (synthetic metadata):

```sh
cd device/msft/talkman/tools/security
python3 -m unittest -v test_platform_checkout.py
```
