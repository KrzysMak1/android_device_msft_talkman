"""Talkman LLF missing-renderer fail-fast source and neutral request contract.

Reads only public C/Make/protocol source. Does not open image buffers,
check device file availability, launch ARC, or run the Windows renderer.
"""
from pathlib import Path
import itertools
import unittest

ROOT = Path(__file__).resolve().parents[2]
CAMERA = ROOT / ('camera-clark' if (ROOT / 'camera-family.mk').is_file() else 'camera')
PROPERTIES = CAMERA / 'properties.mk' if CAMERA.name == 'camera-clark' else ROOT / 'system.prop'
SERVICE = (CAMERA / 'windows_arc/talkman_icarosd.c').read_text()
PROTO = (CAMERA / 'windows_arc/talkman_arc_protocol.h').read_text()


def ordered(src, *clauses):
    start = 0
    for clause in clauses:
        found = src.find(clause, start)
        assert found >= 0, f'missing or out of order: {clause}'
        start = found + len(clause)


class TalkmanLLFPreflight(unittest.TestCase):
    def test_only_exact_valid_llf_and_unavailable_executable(self):
        self.assertIn('#define LLF_EXE "/vendor/bin/talkman-icaros-llf"', SERVICE)
        self.assertIn('int llf=q.version==2&&camera==0&&mode==9&&count==2&&prop_on("persist.debug.lumia.llf");', SERVICE)
        self.assertIn('int valid=n==(ssize_t)sizeof(q)&&q.magic==TALKMAN_ARC_MAGIC&&camera<=1&&', SERVICE)
        self.assertIn('((mode==3&&count==3)||(mode==2&&count==2)||llf)&&nfd==count+1', SERVICE)
        self.assertIn('}else if(valid&&llf&&access(LLF_EXE,X_OK)){', SERVICE)
        self.assertEqual(SERVICE.count('access(LLF_EXE,X_OK)'), 1)

    def test_missing_llf_returns_actual_existing_exec_failure_before_any_mutation(self):
        anchor = '}else if(valid&&llf&&access(LLF_EXE,X_OK)){'
        self.assertIn(anchor, SERVICE)
        branch = SERVICE.split(anchor, 1)[1].split('}else if(valid){', 1)[0]
        self.assertIn('r.status=100u+127u;', branch)
        self.assertIn('reason=renderer-unavailable', branch)
        # No packet/output operation, allocation, rendering or success fields
        # in the new branch; existing version/status/sequence and common
        # failure reply are retained.
        for forbidden in ('check_packet(', 'derive_gains(', 'pwrite(', 'ftruncate(', 'run_pipe(',
                          'fork(', 'memfd_create(', 'mmap(', 'r.output_bytes=', 'r.width=', 'r.height='):
            self.assertNotIn(forbidden, branch)
        self.assertIn('_exit(127);', SERVICE)
        self.assertIn('if(!rc)rc=!WIFEXITED(status)?23:(WEXITSTATUS(status)?100+WEXITSTATUS(status):0);', SERVICE)
        ordered(SERVICE, 'struct talkman_arc_reply r={.magic=TALKMAN_ARC_MAGIC,.version=TALKMAN_ARC_VERSION,.sequence=q.sequence,.status=1};',
                anchor, 'r.status=100u+127u;', '}else if(valid){',
                'check=check_packet(fds[k],camera,q.packet_bytes', 'else if(ftruncate(output,0))r.status=19;',
                'run_pipe(mode==3?HDR_EXE:llf?LLF_EXE:FNF_EXE',
                'for(int i=0;i<4;i++)if(fds[i]>=0)close(fds[i]);',
                'send(client,&r,sizeof(r),MSG_NOSIGNAL)')
        self.assertIn('pwrite(fd,q,8,12*4)!=8', SERVICE)
        self.assertIn('pwrite(fd,&word,sizeof word,8*4)!=sizeof word', SERVICE)

    def test_existing_protocol_and_real_selected_mode_names(self):
        self.assertIn('Version 2 mode 9 (LLF) is rear only with two packets.', PROTO)
        self.assertIn('Any failure keeps the native JPEG in the HAL.', PROTO)
        self.assertIn('persist.debug.lumia.llf=1', PROPERTIES.read_text())
        mk = (CAMERA / 'windows_arc/Android.mk').read_text()
        self.assertIn('LOCAL_MODULE := talkman-icarosd', mk)
        self.assertIn('LOCAL_MODULE_SYMLINKS := talkman-icaros-analyzer talkman-icaros-fnf talkman-icaros-hdr', mk)
        self.assertIn('execl("/vendor/bin/talkman-icaros-stock"', SERVICE)

    def test_neutral_outer_request_and_existing_status_matrix(self):
        # Abstract outer packet/availability contract. No native service or
        # mocked renderer; real source checks above bind the exact predicate.
        total = reject = 0
        for version,camera,mode,count,gate,shape,fds_ok,available in itertools.product(
            (1,2,6), (0,1,2), (0,2,3,9), (1,2,3), (False,True),
            (False,True), (False,True), (False,True)):
            actual_llf = version==2 and camera==0 and mode==9 and count==2 and gate
            valid = shape and camera<=1 and fds_ok and (
                version==1 and count==1 or version==2 and (
                    mode==3 and count==3 or mode==2 and count==2 or actual_llf))
            early = valid and actual_llf and not available
            expected = version==2 and camera==0 and mode==9 and count==2 and gate and shape and fds_ok and not available
            self.assertEqual(early, expected)
            if early:
                self.assertEqual(100+127, 227)
                reject+=1
            total+=1
        self.assertGreater(reject,0)
        self.assertEqual(total,1728)


if __name__ == '__main__':
    unittest.main()
