#!/usr/bin/env python3
"""Take the testable Java out of the frameworks/base patches into <dir>."""
import pathlib
import re
import sys

patches = pathlib.Path(sys.argv[1])
out = pathlib.Path(sys.argv[2])


def added(glob, name):
    """The '+' lines of one file's diff in one patch."""
    text = next(patches.glob(glob)).read_text()
    part = text.split('+++ b/services/core/java/com/android/server/display/color/' + name)[1]
    part = re.split(r'^(?:diff --git |-- $)', part, flags=re.M)[0]
    return [line[1:] for line in part.split('\n') if line.startswith('+')]


(out / 'LumiaColorProfileController.java').write_text(
    '\n'.join(added('0003-*.patch', 'LumiaColorProfileController.java')) + '\n')

dtm = '\n'.join(added('0002-*.patch', 'DisplayTransformManager.java'))
methods = []
for start in ('    /** SurfaceFlinger::calculateColorMatrix', '    /** Row-major Q15'):
    body = dtm[dtm.index(start):]
    methods.append(body[:body.index('\n    }\n') + 7])
constants = re.findall(r'^    private static final (?:float|long) PCC_\w+ = .*;$', dtm, re.M)
(out / 'PccMath.java').write_text(
    'package com.android.server.display.color;\nfinal class PccMath {\n'
    + '\n'.join(constants + methods).replace('private static float[]', 'static float[]')
    + '}\n')
