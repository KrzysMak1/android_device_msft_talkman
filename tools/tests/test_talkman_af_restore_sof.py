"""Exact bridge lifecycle and pure uint32 progress only; no native camera/worker."""
from hashlib import sha1
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
CAMERA = ROOT / ('camera-clark' if (ROOT / 'camera-family.mk').is_file() else 'camera')
AF_PATH = CAMERA / 'windows_af/af_live_bridge.c'
PINS = (('ce043a35bf7ce39d5fd01f80ec1f24d88b9ebeeb',) if CAMERA.name == 'camera-clark'
        else ('5c44ee8c5dc639c9dd4d87de2ab305360e8d283d', 'aed6a98bb38928758ab417cb28b4082356c6ee4b'))

# Exact narrow source projection. Removing ONLY these additions and returning
# the original timeout state block to its original site must restore the whole
# old blob, including all unrelated native, face, measurement and worker paths.
OLD_TIMEOUT = '''   /* 0x3c18 still holds the donor config that never matched: remember it so
    * begin() does not restart on it; repeated timeouts switch Windows CAF off
    * for the session (native AF continues). */
   memcpy(s->stale_cfg,s->object+0x3c18,sizeof(s->stale_cfg));s->cfg_stale=1;
   if(++s->wait_timeouts>=AF_RESTORE_MAX_TIMEOUTS&&!s->caf_off){
    s->caf_off=1;LOG("CAF_DISABLED_AFTER_TIMEOUTS timeouts=%d windows-caf=off-until-new-session",s->wait_timeouts);
   }
   s->phase=0;s->restore_wait=0;pthread_mutex_unlock(&guard);original(stats,out,obj);return;
'''
TIMEOUT = '''static void restore_wait_timeout(struct af_live *s){
 /* 0x3c18 still holds the donor config that never matched: remember it so
  * begin() does not restart on it; repeated timeouts switch Windows CAF off
  * for the session (native AF continues). */
 memcpy(s->stale_cfg,s->object+0x3c18,sizeof(s->stale_cfg));s->cfg_stale=1;
 if(++s->wait_timeouts>=AF_RESTORE_MAX_TIMEOUTS&&!s->caf_off){
  s->caf_off=1;LOG("CAF_DISABLED_AFTER_TIMEOUTS timeouts=%d windows-caf=off-until-new-session",s->wait_timeouts);
 }
 s->phase=0;s->restore_wait=0;reset_restore_sof(s);
}
'''
RESTORE_DECL = 'static void restore(struct af_live *s,void *out,const char *reason,uint32_t frame){\n'
MOVE_DECL = 'static int move(struct af_live *s,const struct af_reply *r,uint32_t frame){\n'
SOF_OLD = ''' if(s&&s->phase==1&&type==27){
  if(s->frame_gate)af_lens_frame_sof(&s->lens_frame,get32(obj,0x5984));
  uint64_t now=now_us();
  if(s->search_deadline&&now>s->search_deadline)restore(s,out,"whole-search-watchdog",get32(obj,0x5984));
  else if(s->deadline&&now>s->deadline)restore(s,out,"SOF-no-progress-watchdog",get32(obj,0x5984));
 }
'''
SOF_NEW = SOF_OLD[:-3] + ''' }else if(s&&s->owned&&s->phase==2&&type==27&&!s->restore_wait_off){
  /* The native port can withhold ALL process callbacks while SOF advances.
   * Count only consecutive SOF deliveries without any process callback;
   * the existing invalid-process budget remains separate. */
  uint32_t sof=get32(obj,0x5984);
  if(af_restore_sof_advance(&s->restore_sof,sof,AF_RESTORE_WAIT_FRAMES)){
   LOG("RESTORE_WAIT_SOF_TIMEOUT frame=%u waited=%u generation=%u timeouts=%d",
       sof,s->restore_sof.without_process,get32(obj,0x3c18),s->wait_timeouts+1);
   /* The native set callback already ran. Leave its output alone. */
   restore_wait_timeout(s);
  }
 }
'''
# Verify old SOF branch is a literal prefix up through its last restore call.
assert SOF_NEW.startswith(SOF_OLD[:-3])
CHANGES = (
    ('#include "af_lens_frame.h"\n', '#include "af_lens_frame.h"\n#include "af_restore_sof_progress.h"\n'),
    (' uint32_t restore_wait;int restore_wait_off',
     ' struct af_restore_sof_progress restore_sof;\n uint32_t restore_wait;int restore_wait_off'),
    (RESTORE_DECL, '''static void reset_restore_sof(struct af_live *s){
 af_restore_sof_reset(&s->restore_sof,get32(s->object,0x5984));
}
''' + RESTORE_DECL),
    (' s->restore_wait=0;s->roi_fallback=0;s->pd_grid_misses=0;',
     ' s->restore_wait=0;reset_restore_sof(s);s->roi_fallback=0;s->pd_grid_misses=0;'),
    (MOVE_DECL, TIMEOUT + MOVE_DECL),
    ('  s->caf_hold=0;s->restore_wait=0;\n',
     '  s->caf_hold=0;s->restore_wait=0;reset_restore_sof(s);\n'),
    (' if(s&&s->owned){if(!s->rgb_wire)s->rgb_wire=calloc(1,sizeof(*s->rgb_wire));af_measure_install(s);}\n',
     ' if(s&&s->phase==2&&(type==2||type==3))reset_restore_sof(s);\n'
     ' if(s&&s->owned){if(!s->rgb_wire)s->rgb_wire=calloc(1,sizeof(*s->rgb_wire));af_measure_install(s);}\n'),
    (SOF_OLD, SOF_NEW),
    (' if(s->phase==2){\n  if((get32(stats,0)&4)',
     ' if(s->phase==2){\n  reset_restore_sof(s);\n  if((get32(stats,0)&4)'),
    (OLD_TIMEOUT, '   restore_wait_timeout(s);pthread_mutex_unlock(&guard);original(stats,out,obj);return;\n'),
    ('  clear_output(s,out,frame);uint32_t status=s->last_status==4?1:2;',
     '  clear_output(s,out,frame);uint32_t status=(s->caf?s->caf_terminal:s->last_status)==4?1:2;'),
)


def blob(data):
    return sha1(f'blob {len(data)}\0'.encode() + data).hexdigest()


def inverse_bridge(raw):
    """Strict recognized new→old inverse for prior exact AF worker fixture."""
    source = raw.decode()
    for before, after in reversed(CHANGES):
        if source.count(after) != 1:
            raise AssertionError('missing or ambiguous exact AF restore delta: '+after[:65])
        source = source.replace(after, before, 1)
    old = source.encode()
    if blob(old) not in PINS:
        raise AssertionError('Unexpected original AF bridge after exact inverse.')
    return old


def forward_bridge(raw):
    source = raw.decode()
    for before, after in CHANGES:
        if source.count(before) != 1:
            raise AssertionError('missing or ambiguous original AF restore site: '+before[:65])
        source = source.replace(before, after, 1)
    return source.encode()


def ordered(text, *clauses):
    position = 0
    for clause in clauses:
        found = text.find(clause, position)
        assert found >= 0, 'missing or out of order: '+clause
        position = found+len(clause)


class AFRestoreSOF(unittest.TestCase):
    def test_exact_raw_forward_and_inverse(self):
        raw = AF_PATH.read_bytes()
        old = inverse_bridge(raw)
        self.assertIn(blob(old), PINS)
        self.assertEqual(forward_bridge(old), raw)
        self.assertEqual(blob((CAMERA / 'windows_af/af_lens_frame.h').read_bytes()),
                         '1f218f2d8311b3986eb72fe7f9c3aeb037c378ad')
        self.assertEqual(blob((CAMERA / 'windows_af/Android.mk').read_bytes()),
                         '1cb1ebe93f780c8162cb3ef99a3673f7e22df67a')

    def test_native_control_once_and_only_after_original(self):
        source = AF_PATH.read_text()
        setter = source.split('int talkman_af_set(',1)[1].split('void talkman_af_process_live(',1)[0]
        ordered(setter, 'int result=original(parameter,out,obj);',
                's->caf_hold=0;s->restore_wait=0;reset_restore_sof(s);',
                'if(s&&s->phase==2&&(type==2||type==3))reset_restore_sof(s);',
                SOF_OLD[:-3], 'else if(s&&s->owned&&s->phase==2&&type==27&&!s->restore_wait_off){',
                'uint32_t sof=get32(obj,0x5984);',
                'af_restore_sof_advance(&s->restore_sof,sof,AF_RESTORE_WAIT_FRAMES)',
                'restore_wait_timeout(s);', 'pthread_mutex_unlock(&guard);return result;')
        branch = setter.split('else if(s&&s->owned&&s->phase==2&&type==27',1)[1]
        for forbidden in ('original(', 'clear_output(', 'publish(', 'pack(', 'move(', 'disconnect_worker(', 'exchange('):
            self.assertNotIn(forbidden, branch)

    def test_existing_restore_stats_and_exact_echo_priority(self):
        source = AF_PATH.read_text()
        self.assertIn('#define AF_RESTORE_WAIT_FRAMES 120u',source)
        self.assertIn('#define AF_RESTORE_MAX_TIMEOUTS 2',source)
        restore = source.split(RESTORE_DECL,1)[1].split('static void restore_wait_timeout(',1)[0]
        ordered(restore,'s->restore_wait=0;reset_restore_sof(s);',
                's->restore_wait_off=!af_default_on("persist.camera.talkman.afrestorewait");',
                's->phase=2;', 'publish_restore(s,out);')
        proc = source.split('void talkman_af_process_live(',1)[1].split('void talkman_af_done(',1)[0]
        block = proc.split(' if(s->phase==2){',1)[1].split(' if(!enabled()||',1)[0]
        ordered(block,'reset_restore_sof(s);',
                'bf->config_id==get32(obj,0x3c18)',
                's->phase=0;s->restore_wait=0;s->wait_timeouts=0;s->cfg_stale=0;',
                'pthread_mutex_unlock(&guard);original(stats,out,obj);return;',
                '!s->restore_wait_off&&++s->restore_wait>AF_RESTORE_WAIT_FRAMES',
                'RESTORE_WAIT_TIMEOUT',
                'restore_wait_timeout(s);pthread_mutex_unlock(&guard);original(stats,out,obj);return;',
                'clear_output(s,out,frame);publish_restore(s,out);')

    def test_shared_timeout_has_only_old_fallback_state_effects(self):
        source = AF_PATH.read_text()
        self.assertEqual(source.count(TIMEOUT), 1)
        body = source.split('static void restore_wait_timeout(struct af_live *s){',1)[1].split(MOVE_DECL,1)[0]
        ordered(body,'memcpy(s->stale_cfg,s->object+0x3c18,sizeof(s->stale_cfg));s->cfg_stale=1;',
                'if(++s->wait_timeouts>=AF_RESTORE_MAX_TIMEOUTS&&!s->caf_off){',
                's->caf_off=1;LOG(', 's->phase=0;s->restore_wait=0;reset_restore_sof(s);')
        for forbidden in ('original(', 'move(', 'pack(', 'publish(', 'clear_output(', 'disconnect_worker(', 'exchange(', 's->caf_hold=', 's->physical=', 's->owned='):
            self.assertNotIn(forbidden,body)
        self.assertEqual(source.count('restore_wait_timeout(s);'),2)
        begin = source.split('static int begin(struct af_live *s,',1)[1].split('int talkman_af_set(',1)[0]
        self.assertIn('caf&&s->caf_off',begin)
        self.assertIn('if(!why&&s->cfg_stale)',begin)
        self.assertIn('memcmp(s->object+0x3c18+4,s->stale_cfg+4,sizeof(s->stale_cfg)-4)',begin)

    def test_actual_pure_helper_compiler_neutral_progress(self):
        header = CAMERA / 'windows_af/af_restore_sof_progress.h'
        self.assertTrue(header.is_file(),'actual SOF counter helper is missing')
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp)/'neutral-progress'
            subprocess.run(['cc','-std=c11','-O1','-Wall','-Wextra','-Werror',
                            '-fsanitize=address,undefined','-fno-omit-frame-pointer',
                            '-I',str(header.parent),str(header.parent/'tests/af_restore_sof_progress_test.c'),
                            '-o',str(binary)],check=True)
            result = subprocess.run([str(binary)],check=True,text=True,capture_output=True,
                                    env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
            self.assertIn('actual pure SOF progress PASS',result.stdout)
            print(result.stdout.strip())


if __name__ == '__main__':
    unittest.main(verbosity=2)
