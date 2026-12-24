# Optional owner-only temporal LSC and integrated camera review

The source changes for LineageOS 19.1 and 24 remain in the owner's private repository; this public note contains only the retrieval and qualification information.

- Repository: `talkman-private`
- Branch: `experiment/lineage-camera-lsc-review`
- Commit: `c3c316045d2e40b47c551a2f4576dde6860b2af9`
- Directory: `camera-lsc-review/`; follow `README.md` for separate LSC patches, exact test-only compatibility delta and latest complete private review bundles.

The review avoids ambiguous replay of a temporal lens-shading request and preserves existing stateless and genuine unsent retry. No tuning, algorithm or default feature activation changed. Standalone source/host 4/4 tests and 904 neutral predicate cases passed per branch; actual client source compiled to host object only. Historical combined review suites passed 79/79 (24), 30/30 (19.1 standalone) and 42/42 (19.1 composed). Current 24 source composition was projected separately; actual owner-generated CPP inputs and full build qualification are required. No actual renderer, camera, ROM or handset/optical parity test.
