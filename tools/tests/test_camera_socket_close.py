"""Run the actual public camera socket sender against local Unix sockets.

No camera service, HAL, device or vendor library is involved. The production
function is compiled with the host's real socket API and only logging omitted.
"""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / 'camera-clark/QCamera2/stack/mm-camera-interface/src/mm_camera_sock.c'
HARNESS = r'''
#include <assert.h>
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#define CDBG(...) ((void)0)

'''
TEST = r'''
static void successful(int type, int passfd) {
    int pair[2], pipefd[2];
    assert(socketpair(AF_UNIX, type, 0, pair) == 0);
    assert(pipe(pipefd) == 0);
    char payload[] = "camera", result[sizeof(payload)] = {0};
    assert(mm_camera_socket_sendmsg(pair[0], payload, sizeof(payload), passfd ? pipefd[0] : -1) == sizeof(payload));
    char control[CMSG_SPACE(sizeof(int))] = {0};
    struct iovec iov = {result, sizeof(result)};
    struct msghdr m = {.msg_iov=&iov, .msg_iovlen=1, .msg_control=control, .msg_controllen=sizeof(control)};
    assert(recvmsg(pair[1], &m, 0) == sizeof(payload));
    assert(!memcmp(payload, result, sizeof(payload)) && !(m.msg_flags & MSG_CTRUNC));
    struct cmsghdr *c = CMSG_FIRSTHDR(&m);
    if(passfd) {
        assert(c && c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS);
        int received = -1; memcpy(&received, CMSG_DATA(c), sizeof(received));
        assert(write(pipefd[1], "X", 1) == 1);
        char x = 0; assert(read(received, &x, 1) == 1 && x == 'X'); close(received);
    } else assert(c == NULL);
    close(pipefd[0]); close(pipefd[1]); close(pair[0]); close(pair[1]);
}
static void closed_peer(int type, int passfd) {
    int pair[2], pipefd[2];
    assert(socketpair(AF_UNIX, type, 0, pair) == 0);
    assert(pipe(pipefd) == 0);
    close(pair[1]);
    pid_t pid = fork(); assert(pid >= 0);
    if(pid == 0) {
        signal(SIGPIPE, SIG_DFL);
        char c='x'; errno=0;
        int result = mm_camera_socket_sendmsg(pair[0], &c, 1, passfd ? pipefd[0] : -1);
        _exit(result == -1 && errno == EPIPE ? 0 : 1);
    }
    int status=0; assert(waitpid(pid,&status,0)==pid);
    if(!WIFEXITED(status) || WEXITSTATUS(status)) {
        fprintf(stderr,"closed peer: type=%d passfd=%d child status=%d signal=%d\n",type,passfd,status,WIFSIGNALED(status)?WTERMSIG(status):0);
        _exit(2);
    }
    close(pipefd[0]); close(pipefd[1]); close(pair[0]);
}
int main(void) {
    for(int passfd=0;passfd<2;++passfd) {
        successful(SOCK_STREAM,passfd); successful(SOCK_DGRAM,passfd); successful(SOCK_SEQPACKET,passfd);
        closed_peer(SOCK_STREAM,passfd); closed_peer(SOCK_SEQPACKET,passfd);
    }
    puts("camera socket: payloads, SCM_RIGHTS and closed peer PASS"); return 0;
}
'''

class CameraSocketClose(unittest.TestCase):
    def test_actual_sender_preserves_payload_and_survives_closed_peer(self):
        code = SOURCE.read_text()
        start = code.index('int mm_camera_socket_sendmsg(')
        end = code.index('/*===', start)
        with tempfile.TemporaryDirectory() as d:
            src = Path(d) / 'test.c'; exe = Path(d) / 'test'
            src.write_text(HARNESS + code[start:end] + TEST)
            subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-O2',str(src),'-o',str(exe)],check=True)
            subprocess.run([str(exe)],check=True)

if __name__ == '__main__':
    unittest.main()
