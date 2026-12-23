# ARC RAW plane alignment — private patch reference

The optional Clark ARC worker source needs the 19.1 RAW-plane alignment correction: a borrowed pixel plane must satisfy its alignment requirement; otherwise the existing copy path is used. This is a source-only parity item, not an installed worker or a camera backend switch.

At the repository owner's request, the actual patch is kept in the owner's private repository, not in this public pull request:

- Private repository: `KrzysMak1/talkman-private`
- Branch: `experiment/lineage24-arc-raw-alignment`
- Path: `lineage24-patches/Talkman24-ARC-raw-plane-alignment.patch`
- [Owner-access patch location](https://github.com/KrzysMak1/talkman-private/blob/experiment/lineage24-arc-raw-alignment/lineage24-patches/Talkman24-ARC-raw-plane-alignment.patch)

The narrow private patch passed 128 synthetic layout/ownership checks with zero mismatches; the predicate and test compile for ARM32 and ARM64 using Android 17 R1 tools. The optional worker must still be rebuilt with its actual local inputs. This documentation does not modify or install executable code, the existing worker binary, the selected camera, policy or runtime. No complete worker build, full ROM or handset result is claimed.
