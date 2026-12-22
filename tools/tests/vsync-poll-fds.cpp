// SPDX-License-Identifier: Apache-2.0
#include "vsync_poll_fds.h"
#include <cassert>
#include <unistd.h>

int main() {
    qhwc::VsyncPollFds<8, 3> table;
    static_assert(table.size() == 24, "eight display slots, three events each");
    for (size_t d = 0; d < 8; ++d) {
        for (size_t e = 0; e < 3; ++e) {
            auto& slot = table.at(d, e);
            assert(&slot == table.entries + 3*d + e);
            assert(slot.fd == -1 && slot.events == 0 && slot.revents == 0);
        }
    }
    // One ordinary readable pipe in the last slot; no physical display.
    int pipefd[2];
    assert(pipe(pipefd) == 0);
    assert(dup2(pipefd[0], STDIN_FILENO) == 0);
    if (pipefd[0] != STDIN_FILENO) close(pipefd[0]);
    table.at(7, 2) = {STDIN_FILENO, POLLIN, 0};
    assert(write(pipefd[1], "x", 1) == 1);
    assert(poll(table.entries, table.size(), 0) == 1);
    assert(table.at(7, 2).revents == POLLIN);
    for (size_t i = 0; i < table.size() - 1; ++i) assert(table.entries[i].revents == 0);
    close(pipefd[1]);
    close(STDIN_FILENO);
}
