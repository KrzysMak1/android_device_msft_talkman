/* Isolated diagnostic for the pinned Clark loader; never installed in the ROM. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/ioctl.h>
struct block { uint32_t size, mapped; void *addr; int32_t fd; uint32_t ion_handle, version; };
struct node { uint32_t number; struct node *next; struct block *block; };
struct entry { struct node *head; uint32_t count; };
static struct entry *entries;
static uintptr_t stack_start, stack_end;
static void dump(const char *phase) {
    for (unsigned i = 0; i < 35; ++i) {
        struct node *n = entries[i].head;
        for (unsigned j = 0; n && j < 8; ++j, n = n->next) {
            struct block *b = n->block;
            printf("BLOCK %s type=%u number=%u size=%u mapped=%u ptr=%p fd=%d stack=%d\n", phase, i, n->number, b->size, b->mapped, b->addr, b->fd, (uintptr_t)b->addr >= stack_start && (uintptr_t)b->addr < stack_end);
        }
    }
}
static int restore_stack(void) {
    int fixed = 0;
    for (unsigned i = 0; i < 35; ++i) {
        for (struct node *n = entries[i].head; n; n = n->next) {
            struct block *b = n->block;
            if ((uintptr_t)b->addr >= stack_start && (uintptr_t)b->addr < stack_end) {
                if (b->mapped) return -1;
                printf("RESTORE_BORROWED_STACK type=%u size=%u ptr=%p\n", i, b->size, b->addr);
                b->addr = NULL; b->size = 0; ++fixed;
            }
        }
    }
    return fixed;
}
int main(int argc, char **argv) {
    if (argc < 2) return 2;
    setvbuf(stdout, NULL, _IONBF, 0);
    if (!strcmp(argv[1], "rtac")) {
        struct { uint32_t count; struct { uint32_t topology, port, copp, n, app, acdb; uint32_t popp[16]; } dev[4]; } info = {0};
        int fd = open("/dev/msm_rtac", O_RDONLY);
        if (fd < 0 || ioctl(fd, _IOR('a', 207, void *), &info) < 0) { perror("RTAC_INFO"); return 8; }
        printf("ACTIVE_DSP_DEVICES=%u\n", info.count);
        for (unsigned i = 0; i < info.count && i < 4; ++i)
            printf("DSP topology=0x%x port=0x%x copp=%u app=0x%x acdb=%u streams=%u asm=0x%x\n", info.dev[i].topology, info.dev[i].port, info.dev[i].copp, info.dev[i].app, info.dev[i].acdb, info.dev[i].n, info.dev[i].popp[1]);
        close(fd); return 0;
    }
    void *lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!lib) { fprintf(stderr, "dlopen: %s\n", dlerror()); return 3; }
    if (argc > 2 && !strcmp(argv[2], "query")) {
        int (*acph)(void) = dlsym(lib, "acph_init");
        int (*rtinit)(void) = dlsym(lib, "acdb_rtac_init");
        void (*rtexit)(void) = dlsym(lib, "acdb_rtac_exit");
        void (*acphexit)(void) = dlsym(lib, "acph_deinit");
        int (*get)(void *, void *, uint32_t *) = dlsym(lib, "acdb_loader_adsp_get_audio_cal");
        if (!acph || !rtinit || !rtexit || !acphexit || !get) return 9;
        printf("READ_ONLY_RTAC_INIT=%d,%d\n", acph(), rtinit());
        const uint32_t ids[] = {0x0b,0x0c,0x0d,0x0f,0x10,0x12,0x13,0x14,0x17,0x18,0x1a,0x1b,0x1c,0x1d,0x24,0x25,0x26,0x27,0x28,0x29};
        for (unsigned j = 0; j < sizeof(ids)/sizeof(ids[0]); ++j) {
            uint32_t cfg[10] = {0,0,0,0,0,0x10003000,48000,0,0x10003005,0x10003000+ids[j]};
            uint8_t data[2048] = {0}; uint32_t len = sizeof(data);
            int result = get(cfg, data, &len);
            printf("DSP_PARAM param=0x%x rc=%d bytes=%u data=", cfg[9], result, len);
            if (!result) for (unsigned i = 0; i < len && i < sizeof(data); ++i) printf("%02x",data[i]);
            puts("");
        }
        rtexit(); acphexit(); dlclose(lib); return 0;
    }
    struct block *mem = dlsym(lib, "mem_data"); entries = dlsym(lib, "cal_data");
    int (*init)(char *, char *, int) = dlsym(lib, "acdb_loader_init_v2");
    void (*deinit)(void) = dlsym(lib, "acdb_loader_deallocate_ACDB");
    void (*send)(int, int, int, int) = dlsym(lib, "acdb_loader_send_audio_cal_v2");
    if (!mem || !entries || !init || !deinit || !send) return 4;
    pthread_attr_t attr; void *stack; size_t stack_size;
    if (pthread_getattr_np(pthread_self(), &attr) || pthread_attr_getstack(&attr, &stack, &stack_size)) return 5;
    pthread_attr_destroy(&attr); stack_start = (uintptr_t)stack; stack_end = stack_start + stack_size;
    printf("LAYOUT block=%zu entry=%zu node=%zu stack=%p..%p\n", sizeof(*mem), sizeof(*entries), sizeof(struct node), stack, (void *)stack_end);
    if (mem[10].size != 4096 || mem[10].mapped != 1 || mem[14].size != 4096 || mem[21].size != 0) return 6;
    mem[10].size = 8192; /* Original Windows ADM definitions require 4316 bytes. */
    int rc = init("msm8994-tomtom-snd-card", "2.1", 0); printf("ACDB_INIT_RETURN=%d\n", rc);
    if (rc) return 7;
    dump("initialized");
    if (argc > 2 && !strcmp(argv[2], "voice")) {
        void (*voice)(int, int) = dlsym(lib, "acdb_loader_send_voice_cal");
        if (!voice) return 10;
        voice(7, 6); dump("voice-handset");
        voice(14, 13); dump("voice-speaker");
        printf("RESTORED=%d\n", restore_stack());
    } else if (argc > 2) {
        send(4, 2, 0x11135, 48000); dump("handset-default");
        if (!strcmp(argv[2], "hold")) {
            puts("READY_CAPTURE"); sleep(4);
            int (*get)(void *, void *, uint32_t *) = dlsym(lib, "acdb_loader_adsp_get_audio_cal");
            uint32_t cfg[10] = {0, 0, 0, 0, 0, 0x10003000, 48000, 0, 0x10003005, 0x1000300f};
            uint8_t data[1024] = {0}; uint32_t len = sizeof(data);
            int result = get ? get(cfg, data, &len) : -1;
            printf("DSP_PARAMETER_READ rc=%d bytes=%u data=", result, len);
            for (unsigned i = 0; i < len && i < 128; ++i) printf("%02x", data[i]);
            puts(""); sleep(10);
        }
        else { send(14, 1, 0x11134, 48000); dump("speaker-default"); }
        printf("RESTORED=%d\n", restore_stack());
    }
    deinit(); puts("DEINIT_OK"); dlclose(lib); return 0;
}
