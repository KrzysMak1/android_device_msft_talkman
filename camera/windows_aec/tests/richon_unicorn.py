#!/usr/bin/env python3
"""B04a: TMultiframeMode 10 through the real engine, Windows decision 0x499d00 and the factory settings.

  TALKMAN_CAMERA_ETC=<...> TALKMAN_FACTORY_DIR=<dir with windows-factory-*.bin> python3 -I richon_unicorn.py
Uniform synthetic scenes (no contrast), synthetic NVM.
"""
import pathlib, struct, sys, tempfile
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from antiband_unicorn import Cam

MODE = '/data/vendor/camera/windows-bracketing-mode'
PROP = 'persist.vendor.camera.talkman.re16.richon'
failures = []


def run(front, level, want, richon, workdir):
    cam = Cam(front, workdir)
    h = cam.h
    h.props['persist.camera.talkman.bracketing'] = '1'
    if richon is not None:
        h.props[PROP] = richon
    h.files[MODE] = str(want).encode()
    outs = [cam.frame(level) for _ in range(24)]
    live = h.files['/data/vendor/camera/windows-bracketing-%s.bin' % ('front' if front else 'rear')]
    mode, scene, state = struct.unpack_from('<3I', live, 16)
    count = struct.unpack_from('<I', live, 40 + 0x2c)[0]
    return dict(mode=mode, scene=scene, count=count, a4=struct.unpack_from('<I', live, 40 + 0xa4)[0],
                ae=[(o['us'], o['ag'], o['dg']) for o in outs])


if __name__ == '__main__':
    work = sys.argv[1] if len(sys.argv) > 1 else tempfile.mkdtemp(prefix='tkaec-')
    # optional second argument: rear or front, so that both can run at the same time
    for front in {'rear': (0,), 'front': (1,)}.get(sys.argv[2] if len(sys.argv) > 2 else '', (0, 1)):
        bright = 800 if front else 200  # the front camera's lux index is higher at the same level
        for level in (bright, 60, 2):
            off = run(front, level, 10, None, work)        # prop unset: 10 is refused like before
            zero = run(front, level, 10, '0', work)
            plain = run(front, level, 1, None, work)       # what "refused" means: OFF
            auto = run(front, level, 0, '1', work)
            rich = run(front, level, 10, '1', work)
            print(f'{"front" if front else "rear"} level {level:3}: off={off["mode"]}/{off["scene"]}x{off["count"]} '
                  f'auto={auto["mode"]}/{auto["scene"]}x{auto["count"]} '
                  f'rich={rich["mode"]}/{rich["scene"]}x{rich["count"]} (mode/scene x frames), t={rich["ae"][-1][0]} us')
            for ok, what in ((off == zero == plain, 'prop off differs from OFF'),
                             (rich['mode'] == 10 and rich['a4'] == 10, 'mode 10 not set'),
                             (off['ae'] == rich['ae'], 'mode 10 changed the preview exposure'),
                             (level != bright or (rich['scene'], rich['count'], auto['scene']) == (3, 3, 1),
                              'bright flat scene: HDR only with "on"')):
                if not ok:
                    failures.append((front, level, what))
                    print('FAIL', what, off['mode'], zero['mode'], plain['mode'], rich)
    print('FAILURES', len(failures))
    sys.exit(1 if failures else 0)
