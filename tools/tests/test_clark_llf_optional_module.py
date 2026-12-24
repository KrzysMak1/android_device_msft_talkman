"""Source/neutral Make evaluation of the optional owner-supplied LLF producer.

No Android build, native executable, ELF payload or extraction is run. Temporary
files containing text are only wildcard markers; rule include files record the
evaluated module metadata and never install or build anything.
"""
from pathlib import Path
from hashlib import sha1
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[2]
MK=ROOT/'camera-clark/windows_arc/Android.mk'
BASE='4ddba6eee155b5a86526fd0c8ed6f839e00e79e9'
DONOR='e31f9ca9c08f2d81f4e9406709138386f9ed93ad'
EDGE='''ifneq ($(wildcard $(LOCAL_PATH)/rom/talkman-icaros-llf),)
LOCAL_REQUIRED_MODULES += talkman-icaros-llf
endif
'''
DECL='''
# LowLightFusion renderer (protocol v2 mode 9, talkman_icaros_llf.c). Like the worker it links
# shaders translated from your own Icaros.dll, so it is not built here and not shipped. Without
# rom/talkman-icaros-llf the service answers a night pair with an error, no fused photo.
ifneq ($(wildcard $(LOCAL_PATH)/rom/talkman-icaros-llf),)
include $(CLEAR_VARS)
LOCAL_MODULE := talkman-icaros-llf
LOCAL_MODULE_CLASS := EXECUTABLES
LOCAL_SRC_FILES := rom/talkman-icaros-llf
LOCAL_VENDOR_MODULE := true
LOCAL_MULTILIB := 32
LOCAL_STRIP_MODULE := false
LOCAL_CHECK_ELF_FILES := false
include $(BUILD_PREBUILT)
endif
'''
FIELDS=('LOCAL_MODULE','LOCAL_MODULE_CLASS','LOCAL_SRC_FILES','LOCAL_REQUIRED_MODULES',
        'LOCAL_VENDOR_MODULE','LOCAL_MULTILIB','LOCAL_STRIP_MODULE','LOCAL_CHECK_ELF_FILES',
        'LOCAL_MODULE_SYMLINKS','LOCAL_INIT_RC','LOCAL_CFLAGS','LOCAL_C_INCLUDES',
        'LOCAL_HEADER_LIBRARIES','LOCAL_SHARED_LIBRARIES')
LLF='talkman-icaros-llf'

def blob(s):
    b=s.encode('utf-8')
    return sha1(f'blob {len(b)}\0'.encode()+b).hexdigest()

def collect(text, markers):
    with tempfile.TemporaryDirectory() as d:
        path=Path(d)
        rom=path/'rom';rom.mkdir()
        for marker in markers:
            # This marker is never passed to an Android build or executed.
            (rom/marker).write_text('NEUTRAL WILDCARD MARKER; NOT AN EXECUTABLE\n')
        (path/'actual.mk').write_text(text)
        (path/'clear.mk').write_text(''.join(f'{name} :=\n' for name in FIELDS))
        vals='|'.join(f'$(strip $({name}))' for name in FIELDS)
        for kind in ('prebuilt','executable'):
            (path/f'{kind}.mk').write_text(f'$(info MODULE|{kind}|{vals})\n')
        (path/'Makefile').write_text('''my-dir = .
CLEAR_VARS := clear.mk
BUILD_PREBUILT := prebuilt.mk
BUILD_EXECUTABLE := executable.mk
include actual.mk
.PHONY: all
all:
''')
        p=subprocess.run(['make','-s','-f','Makefile','all'],cwd=path,
                         check=True,capture_output=True,text=True)
    records={}
    for line in p.stdout.splitlines():
        if line.startswith('MODULE|'):
            row=line.split('|')[1:]
            if len(row)!=len(FIELDS)+1 or row[1] in records:
                raise AssertionError('Malformed/duplicate recorded module')
            records[row[1]]=(row[0],dict(zip(FIELDS,row[1:])))
    return records

class ClarkLLFOptionalModule(unittest.TestCase):
    def test_exact_only_two_donor_insertions(self):
        src=MK.read_text()
        self.assertEqual(src.count(EDGE),1)
        self.assertEqual(src.count(DECL),1)
        self.assertEqual(blob(src.replace(EDGE,'',1).replace(DECL,'',1)),BASE)

    def test_missing_artifact_keeps_original_graph_identical(self):
        text=MK.read_text()
        base=text.replace(EDGE,'',1).replace(DECL,'',1)
        for markers in ((),('talkman-icaros-worker',),('talkman-icaros-temp-gpu',),
                        ('talkman-icaros-worker','talkman-icaros-temp-gpu')):
            with self.subTest(markers=markers):
                actual=collect(text,markers)
                self.assertEqual(actual,collect(base,markers))
                self.assertNotIn(LLF,actual)
                daemon=actual['talkman-icarosd'][1]
                self.assertNotIn(LLF,daemon['LOCAL_REQUIRED_MODULES'].split())

    def test_present_owner_marker_adds_only_optional_module_and_dependency(self):
        text=MK.read_text()
        for markers in ((),('talkman-icaros-worker',),('talkman-icaros-temp-gpu',),
                        ('talkman-icaros-worker','talkman-icaros-temp-gpu')):
            with self.subTest(markers=markers):
                absent=collect(text,markers)
                actual=collect(text,markers+(LLF,))
                self.assertEqual(set(actual),set(absent)|{LLF})
                expected={'LOCAL_MODULE':LLF,'LOCAL_MODULE_CLASS':'EXECUTABLES',
                          'LOCAL_SRC_FILES':'rom/'+LLF,'LOCAL_VENDOR_MODULE':'true',
                          'LOCAL_MULTILIB':'32','LOCAL_STRIP_MODULE':'false','LOCAL_CHECK_ELF_FILES':'false'}
                kind,module=actual.pop(LLF)
                self.assertEqual(kind,'prebuilt')
                self.assertEqual({key:value for key,value in module.items() if value},expected)
                edges=actual['talkman-icarosd'][1]['LOCAL_REQUIRED_MODULES'].split()
                self.assertEqual(edges.count(LLF),1)
                self.assertEqual(edges,absent['talkman-icarosd'][1]['LOCAL_REQUIRED_MODULES'].split()+[LLF])
                actual['talkman-icarosd'][1]['LOCAL_REQUIRED_MODULES']=absent['talkman-icarosd'][1]['LOCAL_REQUIRED_MODULES']
                self.assertEqual(actual,absent)

if __name__=='__main__': unittest.main()
