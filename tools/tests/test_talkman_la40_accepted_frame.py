#!/usr/bin/env python3
"""LA40 optional fallback eligibility on the actual accepted AEC frame."""
from hashlib import sha1, sha256
from pathlib import Path
import subprocess
import tempfile
import unittest
from test_talkman_gamma_queued_metadata import prior_queue_bridge

ROOT = Path(__file__).resolve().parents[2]
GAMMA = ROOT / 'camera-clark/windows_gamma'
if not (GAMMA / 'windows_gamma_bridge.c').is_file():
    GAMMA = ROOT / 'camera/windows_gamma'
SOURCE = GAMMA / 'windows_gamma_bridge.c'
OLD_BLOB = 'a1eb9cbc1e8c82b26e0ca9e63c440938a21f9e1f'
OLD_CALLBACK = '6e9f900e3b4fc634feffcd6bcc6e66ca6676679acd0ff168b6d8e682c08a00dd'
OLD = ('   s->aec=aec;s->aec_time=now;\n'
       '  }\n'
       '  if(valid&&need_la40){pub_profile=gamma_profile(s->fingerprint);pub_session=s->session;}\n')
NEW = ('   s->aec=aec;s->aec_time=now;\n'
       '   if(need_la40){pub_profile=gamma_profile(s->fingerprint);pub_session=s->session;}\n'
       '  }\n')


def blob(data):
    return sha1(b'blob ' + str(len(data)).encode() + b'\0' + data).hexdigest()


def callback(source):
    a = source.index('int talkman_gamma_aec(')
    b = source.index('__attribute__((visibility("default")))', a)
    return source[a:b]


class LA40AcceptedFrame(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.source = prior_queue_bridge(SOURCE.read_text())
        cls.callback = callback(cls.source)

    def test_only_accepted_cache_branch_publishes(self):
        self.assertEqual(self.callback.count(NEW), 1)
        self.assertNotIn(OLD, self.callback)
        old = self.source.replace(NEW, OLD, 1)
        self.assertEqual(blob(old.encode()), OLD_BLOB)
        self.assertEqual(sha256(callback(old).encode()).hexdigest(), OLD_CALLBACK)
        self.assertEqual(old.replace(OLD, NEW, 1), self.source)

    def test_actual_sentinel_session_lock_and_post_guard(self):
        terms = ['int status=original(module,context,event);',
                 'int valid=status&&tone_aec_decode(payload,&aec);',
                 'int pub_profile=-1;uint32_t pub_session=0;',
                 'pthread_mutex_lock(&gamma_guard);',
                 'if(s&&s->session==(gamma_word(event,4)&0xffff0000u)){',
                 'if(!valid)s->aec_time=0;',
                 'else if(!s->aec_time||(int32_t)(aec.frame-s->aec.frame)>0){',
                 NEW, 'pthread_mutex_unlock(&gamma_guard);',
                 'if(valid&&need_la40&&pub_profile>=0){',
                 'talkman_tone_sample((unsigned)pub_profile,pub_session,&aec,now,&tone)',
                 'la40_publish_tone((unsigned)pub_profile,pub_session,aec.frame,idx,gain_q8,now);',
                 'return status;']
        cursor = 0
        for term in terms:
            pos = self.callback.find(term, cursor)
            self.assertGreaterEqual(pos, cursor, term)
            cursor = pos + len(term)

    def test_actual_cache_scalar_eligibility(self):
        # Compile exact context/session and cache body, profile classification
        # and final sentinel (no native context access, worker, table or ioctl).
        a = self.callback.index(' if(s&&s->session==')
        b = self.callback.index(' pthread_mutex_unlock(&gamma_guard);', a)
        body = self.callback[a:b]
        a = self.source.index('static uint32_t gamma_word(')
        b = self.source.index('\n', a)
        word = self.source[a:b]
        a = self.source.index('static int gamma_profile(')
        b = self.source.index('\n}', a) + 2
        profile = self.source[a:b]
        gate = 'valid&&need_la40&&pub_profile>=0'
        self.assertEqual(self.callback.count('if(' + gate + '){'), 1)
        self.assertEqual(blob((GAMMA / 'tone_aec.h').read_bytes()), '8a712d5c8f979c5bd1c427f57a0fd92b2e8c33dd')
        code = r'''
#include <stdint.h>
#include <stdio.h>
#include "tone_aec.h"
/* The actual scalar snippets compiled verbatim. Existing compact formatting
   in gamma_profile has a GCC indentation warning; keep original source. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmisleading-indentation"
WORD_HELPER
PROFILE_HELPER
#pragma GCC diagnostic pop
/* Neutral field-only state, not the native ISP ABI or arbitrary context. */
struct gamma_state { uint32_t session,fingerprint; struct tone_aec aec; uint64_t aec_time; };
struct result { int publish,profile; uint32_t session; };
static struct result actual(struct gamma_state *s, uint32_t session, int valid,int need_la40,
                            struct tone_aec aec,uint64_t now) {
    uint32_t event[2]={0,session};
    int pub_profile=-1;uint32_t pub_session=0;
ACTUAL_BODY
    return (struct result){ FINAL_GATE,pub_profile,pub_session };
}
int main(void) {
    static const uint32_t frames[][2]={{100,100},{100,99},{100,101},{1,UINT32_MAX},
        {UINT32_MAX,1},{UINT32_MAX-1,UINT32_MAX},{100,100+0x80000000u}};
    static const uint32_t fingerprints[]={0x352a339e,0x519d04c0,0xcb872a85,0xa0973fbe,0};
    unsigned n=0,bad=0;
    for (unsigned f=0;f<sizeof(frames)/sizeof(frames[0]);++f)
        for (unsigned prof=0;prof<5;++prof)
            for (int have=0;have<2;++have)
                for (int mode=0;mode<3;++mode) /* missing / mismatched / matching owner */
                    for (int valid=0;valid<2;++valid)
                        for (int need=0;need<2;++need) {
                            struct gamma_state state={.session=0x10000u,.fingerprint=fingerprints[prof],
                                .aec={.frame=frames[f][0],.settled=1,.index=20,.gain=2.0f},
                                .aec_time=have?100u:0u};
                            const struct tone_aec aec={.frame=frames[f][1],.settled=0,.index=30,.gain=3.0f};
                            const uint32_t delta=aec.frame-state.aec.frame;
                            const int accepted=mode==2 && valid && (!have || (delta && delta<0x80000000u));
                            const int expected=accepted && need && prof<4;
                            const int expected_profile=accepted && need && prof<4 ? (int)(prof/2) : -1;
                            const uint32_t expected_session=accepted && need ? 0x10000u : 0u;
                            const struct result got=actual(mode?&state:NULL,mode==2?0x10003u:0x20003u,valid,need,aec,500u);
                            const uint64_t expected_time=accepted?500u:mode==2&&!valid?0u:have?100u:0u;
                            ++n;
                            if (got.publish!=expected || got.profile!=expected_profile || got.session!=expected_session ||
                                state.aec_time!=expected_time || state.aec.frame!=(accepted?frames[f][1]:frames[f][0]) ||
                                state.aec.index!=(accepted?30:20) || state.aec.settled!=(accepted?0u:1u) || state.aec.gain!=(accepted?3.0f:2.0f)) {
                                if (bad<4) fprintf(stderr,"publication mismatch old=%u new=%u have=%d mode=%d valid=%d need=%d profile=%u\n",
                                    frames[f][0],frames[f][1],have,mode,valid,need,prof);
                                ++bad;
                            }
                        }
    if (bad) { fprintf(stderr,"%u/%u actual accepted-cache cases failed\n",bad,n); return 1; }
    printf("%u actual accepted-cache cases passed\n",n);return 0;
}
'''
        for label, value in (('WORD_HELPER', word), ('PROFILE_HELPER', profile), ('ACTUAL_BODY', body), ('FINAL_GATE', gate)):
            self.assertEqual(code.count(label), 1)
            code = code.replace(label, value)
        with tempfile.TemporaryDirectory(prefix='talkman-la40-cache-') as name:
            path = Path(name) / 'scalar.c'
            exe = Path(name) / 'scalar'
            path.write_text(code)
            subprocess.run(['gcc', '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=undefined', '-fno-sanitize-recover=all', '-I', str(GAMMA), str(path), '-o', str(exe)], check=True)
            result = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(result.stdout.strip(), '840 actual accepted-cache cases passed')
            print(result.stdout.strip())


if __name__ == '__main__':
    unittest.main()
