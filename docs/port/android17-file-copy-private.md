# Android 17 file-copy compatibility — owner-private patch

A normal file-copy functionality gap was identified in the selected Android 17 R1 source on the legacy kernel. This PR intentionally contains documentation only, per the owner's request. The reviewed implementation and neutral regression tests remain in the owner's private repository:

[Private patch (owner access required)](https://github.com/KrzysMak1/talkman-private/blob/431824a8b3016c0dac1a93b3738e5a80f7d8ec07/lineage24-system-patches/Talkman24-device-installd-copy-fallback.patch)

It targets the public hardware test aggregate `119d7d3ca11c96bd703dfdeb508a875f03d06d48` (tree `39c41e0d18bf12245515aa9cdbddd8607fd7033b`). The owner-private README records its exact digest and expected resulting tree. The local aggregate passed 34 neutral manifest tests; the extracted changed function compiled for both Android R1 ABIs. The note does not apply the patch, backport a kernel syscall, or prove a complete ROM or phone runtime.
