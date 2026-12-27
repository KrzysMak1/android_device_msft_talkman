/* NOT 1:1 with Windows. Exercise the actual shared ABI, including interrupted writes. */
#define _GNU_SOURCE
#include <assert.h>
#include <signal.h>
#include <stdio.h>
#include <sys/wait.h>
#include "../talkman_frameboard.h"

static struct fb_ring stress;
static uint32_t done, started;
static void *reader(void *unused)
{
    (void)unused;
    unsigned copies = 0;
    uint32_t words[898];
    __atomic_add_fetch(&started, 1, __ATOMIC_RELEASE);
    do {
        if (!fb_find(&stress, FB_LSC, 7, FB_LATEST, 0, 0, words, sizeof(words)))
            continue;
        for (unsigned i = 1; i < 898; ++i) assert(words[i] == words[0] + i);
        ++copies;
    } while (!__atomic_load_n(&done, __ATOMIC_ACQUIRE) || !copies);
    return NULL;
}

int main(void)
{
    struct fb_ring *r = mmap(NULL, sizeof(*r), PROT_READ | PROT_WRITE,
                             MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    assert(r != MAP_FAILED);
    uint32_t x = 0;
    for (uint32_t i = 1; i <= 65; ++i)
        fb_store(r, FB_SOF, 1, i, 1000 + i, &i, sizeof(i));
    assert(!fb_find(r, FB_SOF, 1, FB_FRAME, 33, 0, &x, 4));
    assert(!fb_find(r, FB_SOF, 2, FB_FRAME, 65, 0, &x, 4));
    assert(fb_find(r, FB_SOF, 1, FB_FRAME, 65, 0, &x, 4) && x == 65);
    fb_store(r, FB_SOF, 1, 63, 1065, &x, 4);
    x = 70;
    fb_store(r, FB_SOF, 1, 61, 1065, &x, 4);
    assert(fb_find(r, FB_SOF, 1, FB_TIME, 1065, 0, &x, 4) && x == 70);
    assert(fb_find(r, FB_SOF, 1, FB_LATEST, 0, 0, &x, 4) && x == 70);
    memset(r, 0, sizeof(*r));
    r->head = UINT32_MAX - 1;
    for (uint32_t i = 1; i <= 3; ++i)
        fb_store(r, FB_DNG, 9, i, i == 1 ? 101 : 105, &i, 4);
    assert(!fb_find(r, FB_DNG, 9, FB_TIME, 103, 1, &x, 4));
    assert(fb_find(r, FB_DNG, 9, FB_TIME, 103, 2, &x, 4) && x == 3);
    assert(fb_find(r, FB_DNG, 9, FB_TIME, 102, 2, &x, 4) && x == 1);
    assert(fb_find(r, FB_DNG, 9, FB_FRAME, 2, 0, &x, 4) && x == 2);
    puts("PASS wrap, epoch, exact, nearest and newest tie");
    /* A killed overwrite must not return the old slot with a new first word. */
    fb_store(r, FB_SOF, 9, 2, 107, &x, 4);
    pid_t pid = fork();
    assert(pid >= 0);
    if (!pid) {
        struct fb_slot *s = &r->slots[2];
        fb_begin(s);
        __atomic_store_n(&s->payload[0], 999, __ATOMIC_RELAXED);
        raise(SIGKILL);
        _exit(1);
    }
    int status;
    assert(waitpid(pid, &status, 0) == pid && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
    assert(!fb_find(r, FB_SOF, 9, FB_FRAME, 2, 0, &x, 4));
    x = 4;
    fb_store(r, FB_SOF, 9, 2, 108, &x, 4);
    assert(fb_find(r, FB_SOF, 9, FB_FRAME, 2, 0, &x, 4) && x == 4);
    munmap(r, sizeof(*r));
    puts("PASS SIGKILL mid-write and odd-slot recovery");
    pthread_t t[4];
    for (unsigned i = 0; i < 4; ++i) assert(!pthread_create(t+i, NULL, reader, NULL));
    while (__atomic_load_n(&started, __ATOMIC_ACQUIRE) != 4) sched_yield();
    for (unsigned n = 1; n <= 20000; ++n) {
        uint32_t data[898];
        for (unsigned i = 0; i < 898; ++i) data[i] = n + i;
        fb_store(&stress, FB_LSC, 7, n, 0, data, sizeof(data));
    }
    __atomic_store_n(&done, 1, __ATOMIC_RELEASE);
    for (unsigned i = 0; i < 4; ++i) assert(!pthread_join(t[i], NULL));
    puts("PASS 20000 full LSC records, four concurrent readers");
    return 0;
}
