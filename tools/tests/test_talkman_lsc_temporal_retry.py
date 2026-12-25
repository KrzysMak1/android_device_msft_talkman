#!/usr/bin/env python3
"""LSC stateful request retry contract; compile-only client, pure scalar tests."""
from hashlib import sha1, sha256
from pathlib import Path
import re
import subprocess
import tempfile
import unittest
from test_talkman_color_original_decline import prior_blc_client

ROOT = Path(__file__).resolve().parents[2]
LSC = ROOT / 'camera-clark/windows_lsc'
if not (LSC / 'lsc_client.c').is_file():
    LSC = ROOT / 'camera/windows_lsc'
SOURCE = LSC / 'lsc_client.c'
OLD_BLOB = '3897e0190866c91fb16ba0455a888e27b219f613'
OLD_BLOCK = '1372f9cf3b3503f44a2a7199b91e3d061160a3570495a4505ab148bbab0bc650'
OLD_SEND = '  if(send(descriptor,request,input_bytes,MSG_NOSIGNAL)!=(ssize_t)input_bytes||\n'
NEW_SEND = '  const ssize_t sent=send(descriptor,request,input_bytes,MSG_NOSIGNAL);\n  if(sent!=(ssize_t)input_bytes||\n'
OLD_COMMENT = '    * normal absent-worker backoff or a multi-second calibration gap.\n'
NEW_COMMENT = OLD_COMMENT + '    * Temporal history may advance before a reply is lost: retry its\n    * unqueued (negative send) request only, not ambiguous delivery.\n'
OLD_RETRY = '   if(cached&&!attempt){close(descriptor);descriptor=-1;continue;}\n'
NEW_RETRY = '   if(cached&&!attempt&&(!temporal||sent<0)){close(descriptor);descriptor=-1;continue;}\n'
CHANGES = ((OLD_SEND, NEW_SEND), (OLD_COMMENT, NEW_COMMENT), (OLD_RETRY, NEW_RETRY))


def blob(data):
    return sha1(b'blob ' + str(len(data)).encode() + b'\0' + data).hexdigest()


def exchange_block(source):
    start = source.index('static int exchange_size(')
    end = source.index('static int exchange(', start + 1)
    return source[start:end]


class TemporalRetry(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.source = prior_blc_client(SOURCE.read_text())
        if blob(cls.source.encode()) == '274c65811427aa5c1b5453f575d21f9d40fc0c05':
            # Invert only the separately reviewed local BLC eligibility guard.
            # The independent BLC test validates the raw source before this projection.
            guard = (' if(sensor>1||!input||!output||input->analog_q8<256||input->analog_q8>65535||\n'
                     '    input->digital_q8<256||input->digital_q8>65535||input->reserved)return -1;\n')
            if cls.source.count(guard) != 1:
                raise AssertionError('missing exact BLC guard')
            cls.source = cls.source.replace(guard, '', 1)
            if blob(cls.source.encode()) != '3c87aa36c22130f7e83040bd24f961c679e6149a':
                raise AssertionError('BLC inverse does not restore temporal client')
        cls.exchange = exchange_block(cls.source)

    def test_exact_intended_delta_and_all_previous_paths(self):
        """Original transport and all other source are recovered byte-exactly."""
        old = self.source
        for before, after in CHANGES:
            self.assertEqual(old.count(after), 1)
            old = old.replace(after, before, 1)
        self.assertEqual(blob(old.encode()), OLD_BLOB)
        self.assertEqual(sha256(exchange_block(old).encode()).hexdigest(), OLD_BLOCK)
        forward = old
        for before, after in CHANGES:
            self.assertEqual(forward.count(before), 1)
            forward = forward.replace(before, after, 1)
        self.assertEqual(forward, self.source)

    def test_real_transport_keeps_short_circuit_and_failure_order(self):
        text = self.exchange
        terms = ['pthread_mutex_lock(&lock);', 'if(!cached&&now.tv_sec<retry_after)goto done;',
                 'for(unsigned attempt=0;attempt<2;++attempt)', 'request[1]=++sequence;',
                 NEW_SEND, 'recv(descriptor,output,bytes,MSG_TRUNC)!=(ssize_t)bytes)',
                 NEW_RETRY, 'goto failed;', 'if(header[0]!=magic||header[1]!=sequence||header[2])goto failed;',
                 'status=0;retry_after=0;goto done;', 'failed:', 'if(descriptor>=0)close(descriptor);',
                 'descriptor=-1;retry_after=now.tv_sec+5;', 'descriptors[slot]=descriptor;retries[slot]=retry_after;',
                 'pthread_mutex_unlock(&lock);return status;']
        cursor = 0
        for term in terms:
            at = text.find(term, cursor)
            self.assertGreaterEqual(at, cursor, term)
            cursor = at + len(term)
        self.assertEqual(text.count('send(descriptor,request,input_bytes,MSG_NOSIGNAL)'), 1)
        self.assertEqual(text.count('recv(descriptor,output,bytes,MSG_TRUNC)'), 1)

    def test_actual_compiled_temporal_retry_predicate(self):
        temporal, = re.findall(r'^ (const int temporal=[^;]+;)$', self.exchange, re.M)
        retry, = re.findall(r'^   if\((.+)\)\{close\(descriptor\);descriptor=-1;continue;\}$', self.exchange, re.M)
        code = r'''
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <sys/types.h>
#include "lsc_protocol.h"
static int actual(uint32_t magic,int cached,unsigned attempt,ssize_t sent) {
    (void)sent;  /* old predicate also compiles, so RED is a real semantic failure */
    TEMPORAL_CLASSIFICATION
    (void)temporal;  /* old condition ignores the classification */
    return RETRY_PREDICATE;
}
int main(void) {
    static const uint32_t magic[] = {LSC_TEMPORAL_MAGIC,LSC_TEMPORAL_META_MAGIC,
        LSC_MAGIC,LSC_META_MAGIC,LSC_ORIGINAL_CCT_MAGIC,LSC_ORIGINAL_CCT_META_MAGIC,
        LSC_ORIGINAL_CCT_LUX_MAGIC,LSC_ORIGINAL_CCT_LUX_META_MAGIC,LINEAR_MAGIC,
        COLOR_VIEW_MAGIC,COLOR_STILL_MAGIC,COLOR_ORIGINAL_VIEW_MAGIC,COLOR_ORIGINAL_STILL_MAGIC,
        COLOR_SRGB_VIEW_MAGIC,COLOR_SRGB_STILL_MAGIC};
    static const ssize_t sends[] = {-100,-1,0,1,19,20,31,32,127,128};
    unsigned n=0,bad=0;
    for (unsigned m=0;m<sizeof(magic)/sizeof(magic[0]);++m)
        for (int cached=0;cached<2;++cached)
            for (unsigned attempt=0;attempt<3;++attempt)
                for (unsigned s=0;s<sizeof(sends)/sizeof(sends[0]);++s) {
                    const int expected=cached && attempt==0 && (m>=2 || sends[s]<0);
                    const int got=actual(magic[m],cached,attempt,sends[s]);
                    ++n;
                    if (got!=expected) {
                        if (bad<4) fprintf(stderr,"retry mismatch magic=%08x cached=%d attempt=%u sent=%zd\n",magic[m],cached,attempt,sends[s]);
                        ++bad;
                    }
                }
    /* On a transport failure after full send, a temporal request cannot
       take the automatic reconnect, whereas known-unsent can retry once. */
    for (unsigned m=0;m<2;++m) {
        ++n;
        if (actual(magic[m],1,0,sizeof(struct lsc_temporal_request))) ++bad;
        ++n;
        if (!actual(magic[m],1,0,-1) || actual(magic[m],1,1,-1)) ++bad;
    }
    if (bad) { fprintf(stderr,"%u/%u real predicate cases failed\n",bad,n); return 1; }
    printf("%u real predicate cases passed\n",n); return 0;
}
'''
        self.assertEqual(code.count('TEMPORAL_CLASSIFICATION'), 1)
        self.assertEqual(code.count('RETRY_PREDICATE'), 1)
        code = code.replace('TEMPORAL_CLASSIFICATION', temporal).replace('RETRY_PREDICATE', retry)
        with tempfile.TemporaryDirectory(prefix='talkman-lsc-retry-') as name:
            src = Path(name) / 'scalar.c'
            exe = Path(name) / 'scalar'
            src.write_text(code)
            subprocess.run(['gcc', '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=undefined', '-fno-sanitize-recover=all', '-I', str(LSC), str(src), '-o', str(exe)], check=True)
            result = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(result.stdout.strip(), '904 real predicate cases passed')
            print(result.stdout.strip())

    def test_actual_client_compiles_only(self):
        """Compile selected honest source with host C/Linux headers; never load it."""
        self.assertEqual(blob((LSC / 'lsc_client.h').read_bytes()), '437626020d3c3dbfbf6f64606d22a1d4965e5808')
        self.assertEqual(blob((LSC / 'lsc_protocol.h').read_bytes()), '54f7a700226c58e232722052d2c364e4bb09bcac')
        with tempfile.TemporaryDirectory(prefix='talkman-lsc-client-object-') as name:
            output = Path(name) / 'lsc_client.o'
            subprocess.run(['gcc', '-std=gnu11', '-Os', '-Wall', '-Wextra', '-Werror',
                            '-fvisibility=hidden', '-c', str(SOURCE), '-o', str(output)], check=True)
            self.assertEqual(output.read_bytes()[:4], b'\x7fELF')
            # Object only: no DSO link and no execution of production code.
            print('actual lsc_client.c compile-only host object PASS')


if __name__ == '__main__':
    unittest.main()
