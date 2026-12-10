/* misr: read the MDSS MISR CRC of one display interface (Lumia 950, msm8994).
 *   misr arm BLOCK      arm a single-frame CRC on BLOCK (msm_mdp.h: 1=DSI0, 2=DSI1)
 *   misr get BLOCK      wait for the armed frame and print the CRC (hex)
 * Read-only for the display content; only the MISR debug registers are touched. */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <linux/msm_mdp.h>

int main(int argc, char **argv) {
    if (argc != 3) { fprintf(stderr, "usage: misr arm|get BLOCK\n"); return 2; }
    int fd = open("/dev/graphics/fb0", O_RDWR);
    if (fd < 0) { perror("open fb0"); return 1; }
    struct msmfb_metadata m;
    memset(&m, 0, sizeof(m));
    m.op = metadata_op_crc;
    m.data.misr_request.block_id = atoi(argv[2]);
    if (!strcmp(argv[1], "arm")) {
        m.data.misr_request.frame_count = 1;
        m.data.misr_request.crc_op_mode = MISR_OP_SFM;
        if (ioctl(fd, MSMFB_METADATA_SET, &m)) { perror("MISR set"); return 1; }
        puts("armed");
    } else {
        if (ioctl(fd, MSMFB_METADATA_GET, &m)) { perror("MISR get"); return 1; }
        printf("%08x\n", m.data.misr_request.crc_value[0]);
    }
    close(fd);
    return 0;
}
