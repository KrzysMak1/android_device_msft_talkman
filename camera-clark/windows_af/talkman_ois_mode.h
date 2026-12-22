#ifndef TALKMAN_OIS_MODE_H
#define TALKMAN_OIS_MODE_H

#include <errno.h>
#include <stdint.h>

/* The pinned AF core reports 1=preview, 2=video, 3=snapshot.
 * Runtime 4/5/6 are optional extended commands on the same sysfs node.
 */
static inline int talkman_ois_request(uint32_t runmode, int (*send_mode)(char))
{
    if (runmode < 1 || runmode > 3)
        return -EINVAL;
    int rc = send_mode((char)('3' + runmode));
    if (rc == -EINVAL)
        rc = send_mode(runmode == 2 ? '2' : '1');
    return rc;
}

#endif
