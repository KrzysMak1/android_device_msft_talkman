// Read real fbdev metadata. Optional bounded rendering never changes boot policy.
#include <fcntl.h>
#include <grp.h>
#include <linux/fb.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <minui/minui.h>

static bool Info() {
    const int fd = open("/dev/graphics/fb0", O_RDONLY | O_CLOEXEC);
    if (fd < 0) { perror("open fb0"); return false; }
    fb_fix_screeninfo f{};
    fb_var_screeninfo v{};
    bool ok = ioctl(fd, FBIOGET_FSCREENINFO, &f) == 0 &&
              ioctl(fd, FBIOGET_VSCREENINFO, &v) == 0;
    if (!ok) perror("fb info");
    close(fd);
    if (ok) {
        printf("fb id=%.16s x=%u y=%u virtual=%ux%u offset=%u,%u bpp=%u "
               "stride=%u memory=%u type=%u visual=%u activate=%u "
               "r=%u/%u g=%u/%u b=%u/%u a=%u/%u\n",
               f.id, v.xres, v.yres, v.xres_virtual, v.yres_virtual,
               v.xoffset, v.yoffset, v.bits_per_pixel, f.line_length,
               f.smem_len, f.type, f.visual, v.activate,
               v.red.offset, v.red.length, v.green.offset, v.green.length,
               v.blue.offset, v.blue.length, v.transp.offset, v.transp.length);
    }
    return ok;
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc == 2 && (strcmp(argv[1], "--as-charger") == 0 ||
                      strcmp(argv[1], "--as-charger-with-graphics") == 0)) {
        const gid_t groups[] = {1000, 3010, 1004, 1003};
        const size_t count = strcmp(argv[1], "--as-charger") == 0 ? 3 : 4;
        if (setgroups(count, groups) != 0 || setgid(1000) != 0 || setuid(1000) != 0) {
            perror("set charger credentials");
            return 5;
        }
        printf("Testing uid=%u gid=%u graphics-group=%d\n", getuid(), getgid(), count == 4);
        return Info() ? 0 : 1;
    }
    if (!Info()) return 1;
    if (argc == 1) return 0;
    if (argc != 3 || strcmp(argv[1], "--render") != 0) return 2;
    if (gr_init() != 0) { fprintf(stderr, "gr_init failed\n"); return 3; }
    printf("minui framebuffer %dx%d\n", gr_fb_width(), gr_fb_height());
    GRSurface* icon = nullptr;
    const int result = res_create_display_surface(argv[2], &icon);
    if (result != 0 || icon == nullptr) {
        fprintf(stderr, "PNG load failed: %d\n", result);
        gr_exit();
        return 4;
    }
    for (int i = 0; i < 2; ++i) {
        gr_color(0, 0, 0, 255);
        gr_clear();
        gr_blit(icon, 0, 0, icon->width, icon->height,
                (gr_fb_width() - icon->width) / 2,
                (gr_fb_height() - icon->height) / 2);
        gr_flip();
    }
    printf("stock battery asset submitted; waiting 30 seconds\n");
    Info();
    sleep(30);
    delete icon;
    gr_exit();
    return 0;
}
