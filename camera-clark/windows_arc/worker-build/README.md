# Building `talkman-icaros-worker`

`talkman-icaros-worker` (source `../talkman_icaros_worker.c`) is the optional persistent ARC GPU
worker (`persist.vendor.camera.talkman.re16.arcworker=1`). **No binary is shipped**: it links a
table of GLSL shaders translated from your Windows `Icaros.dll`. Without
`../rom/talkman-icaros-worker` the ROM builds and works without the worker.

`build-worker.sh` is the recipe the maintainer used. It is not self-contained:

* the workspace given in `WORK` needs the `android-19` tree (clang and bionic),
  `camera-re13-20261207/known-fixes/tests/arm-env.sh`, the harness headers of
  `camera-parity-20261113/gamma/` and `camera-re9-20261204/temp2/`
  (mostly in the `talkman-port-notes` repository);
* `camera-parity-20261113/gamma/icaros_shaders_gles.h` is generated from your own `Icaros.dll`
  (DXBC to GLSL). It is Microsoft-derived and is not published, nor is its generator yet.

`gl.py` and `program_cache.h` are applied to a temporary copy of the harness GLES bridge
(on-disk program cache).
