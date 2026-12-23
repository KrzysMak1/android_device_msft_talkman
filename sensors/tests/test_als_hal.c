/* Host-only test of the actual selected HAL: mock I2C and clock, refuse open().
 * Compile separately for stock and nominal. HAL_SRC is the full module source.
 */
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#include <linux/input.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/system_properties.h>
#include <time.h>
#include <unistd.h>
#include <hardware/sensors.h>

static int64_t tm_test_now;
static uint8_t test_id = 0x39, reg_trace[64], val_trace[64];
static uint16_t test_ch0=16000, test_ch1=3200, test_pdata=90;
static unsigned writes;
static int test_clock(clockid_t type,struct timespec *ts) {
    (void)type; ts->tv_sec=tm_test_now/1000000000; ts->tv_nsec=tm_test_now%1000000000; return 0;
}
static int test_bus(int fd, unsigned long op, void *arg) {
    assert(op==I2C_RDWR && fd==1007);
    struct i2c_rdwr_ioctl_data *x=arg; struct i2c_msg *m=x->msgs;
    assert(m->addr==0x39 && !m->flags);
    if (x->nmsgs==1) {
        assert(m->len==2 && writes<64);
        reg_trace[writes]=m->buf[0]; val_trace[writes++]=m->buf[1]; return 0;
    }
    assert(x->nmsgs==2 && m->len==1 && m[1].addr==0x39 && m[1].flags==I2C_M_RD);
    if (m->buf[0]==0x92 && m[1].len==1) { *m[1].buf=test_id; return 0; }
    assert(m->buf[0]==0xb4 && m[1].len==6);
    uint16_t u[]={test_ch0,test_ch1,test_pdata};
    for (unsigned i=0;i<3;i++){ m[1].buf[2*i]=u[i]; m[1].buf[2*i+1]=u[i]>>8; }
    return 0;
}
int __system_property_set(const char *n,const char *v) { (void)n;(void)v; abort(); }
int __system_property_get(const char *n,char *v) { (void)n;(void)v; abort(); }
static int blocked_open(const char *p,int flags,...) { (void)p;(void)flags; abort(); }
static FILE *blocked_fopen(const char *p,const char *m) { (void)p;(void)m; abort(); }
#define open(...) blocked_open(__VA_ARGS__)
#define fopen(...) blocked_fopen(__VA_ARGS__)
#define ioctl(fd,op,arg) test_bus(fd,op,arg)
#define clock_gettime(cl,ts) test_clock(cl,ts)
#include HAL_SRC

static void poll_apds(int expected_prox, int expected_light, float distance, float lux) {
    sensors_event_t prox, light; int gotp, gotl;
    assert(apds_read_both(&gotp,&prox,&gotl,&light)==0);
    assert(gotp==expected_prox && gotl==expected_light);
    if (gotp) assert(prox.distance==distance && prox.sensor==HANDLE_PROX);
    if (gotl) assert(fabsf(light.light-lux)<0.02f && light.sensor==HANDLE_LIGHT);
}
int main(void) {
    g_i2c7=1007;
    pthread_cond_init(&g_cv,NULL); g_cv_ready=1;
    assert(apds_init()==0 && writes==6 && reg_trace[5]==0x8f && val_trace[5]==0x20);
    assert(activate(NULL,HANDLE_PROX,1)==0 && writes==7);
    poll_apds(1,0,0,0); assert(writes==7);
    assert(activate(NULL,HANDLE_LIGHT,1)==0);
#ifdef TALKMAN_ALS_NOMINAL
    assert(writes==12 && reg_trace[10]==0x8f && val_trace[10]==0x22);
    poll_apds(1,0,0,0);
    test_pdata=0; tm_test_now=249999999;
    poll_apds(1,0,5,0);
    tm_test_now++; poll_apds(0,1,0,3711.641f);
#else
    assert(writes==8);
    poll_apds(1,1,0,5221.632f);
    test_pdata=0; tm_test_now=249999999; poll_apds(1,0,5,0);
    tm_test_now++; poll_apds(0,0,0,0);
#endif
    assert(activate(NULL,HANDLE_LIGHT,0)==0);
    unsigned n=writes; test_pdata=90; test_ch0=2; test_ch1=0;
    poll_apds(1,0,0,0); assert(writes==n);
    assert(activate(NULL,HANDLE_PROX,0)==0 && writes==n+1 && val_trace[n]==0);
#ifdef TALKMAN_ALS_NOMINAL
    test_id=0x40; assert(apds_init()==0); n=writes;
    assert(activate(NULL,HANDLE_LIGHT,1)==0 && writes==n+1); /* old generic enable only */
    poll_apds(0,0,0,0); assert(writes==n+1);
#endif
    puts("Actual HAL: mocked APDS controls, ALS events, concurrent proximity and inactive behavior passed.");
}
