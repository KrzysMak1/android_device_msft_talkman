#!/usr/bin/env python3
"""The display options must stay off by default and agree with each other."""
import pathlib
import re
import sys

root = pathlib.Path(__file__).resolve().parents[3]


def read(path):
    return (root / path).read_text()


def check(ok, what):
    if not ok:
        sys.exit('FAIL: ' + what)


def guarded(text, variable):
    """Lines of text outside every `ifeq ($(variable),true)` block."""
    return re.sub(r'ifeq \(\$\(%s\),true\).*?\nendif' % variable, '', text, flags=re.S)


mk = read('display/display.mk')
for var, word in (('TALKMAN_DISPLAY_PATCHES', 'colour_hw'),
                  ('TALKMAN_LIVEDISPLAY', 'livedisplay-service'),
                  ('TALKMAN_VULKAN_TESTS', 'talkman-vk-')):
    check(word in mk and word not in guarded(mk, var), word + ' only with ' + var)
    check(not re.search(r'^\s*%s\s*[:?]?=' % var,
                        read('device.mk') + read('BoardConfig.mk') + mk, re.M),
          var + ' is not set by the tree')
# The service's Android.bp selects on a boolean, a string variable fails to build.
check('soong_config_set_bool,livedisplay_sysfs,enable_dcc,true' in mk, 'soong bool')

# Every PCC node the framework writes has a label and an owner.
patch = next((root / 'display/patches/frameworks/base').glob('0002-*.patch')).read_text()
nodes = set(re.findall(r'"/sys/class/graphics/fb0/(\w+)"', patch))
check(nodes == {'pcc_matrix', 'pcc_format'}, 'PCC nodes in the patch: %s' % nodes)
for node in nodes:
    path = '/devices/virtual/graphics/fb0/' + node
    check(path + ' u:object_r:sysfs_livedisplay_tuneable' in
          read('display/sepolicy-patched/genfs_contexts'), 'label of ' + node)
    check('chown system system /sys' + path in
          read('display/talkman-display-calibration.rc'), 'owner of ' + node)

# The controller reads what init copies.
lumia = next((root / 'display/patches/frameworks/base').glob('0003-*.patch')).read_text()
calibration = re.search(r'CALIBRATION = "([^"]+)"', lumia).group(1)
check(calibration in read('display/talkman-display-calibration.rc'), 'calibration path')

# Extra dim is offered only together with the framework fix.
name = 'config_reduceBrightColorsAvailable">'
res = '/frameworks/base/core/res/res/values/display_color.xml'
check(name + 'false' in read('overlay-color' + res), 'Extra dim off by default')
check(name + 'true' in read('display/overlay-patched' + res), 'Extra dim with patches')
print('OK: display options and their wiring')
