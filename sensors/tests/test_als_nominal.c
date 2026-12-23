/* Offline: no device nodes, bus, sensor data or calibration files. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "../talkman_als_nominal.h"

struct op { unsigned reg, val; };
static struct op trace[80];
static unsigned n;
static int fails_left;
static int fail_reg;
static int64_t time_ns;

static int write_test(uint8_t reg, uint8_t val)
{
    assert(n < sizeof(trace)/sizeof(trace[0]));
    trace[n++] = (struct op){reg,val};
    if (reg == fail_reg && fails_left > 0) { --fails_left; return -1; }
    return 0;
}
static int64_t clock_test(void) { return time_ns; }
static void check_restart(unsigned start, unsigned gain)
{
    const struct op expect[] = {{0,5}, {1,219}, {15,0x20|gain}, {0,7}};
    for (unsigned i=0; i<4; ++i) {
        assert(trace[start+i].reg == expect[i].reg);
        assert(trace[start+i].val == expect[i].val);
    }
}
#define sample(c0,c1) (tm_als_prepare_read(&s,write_test,clock_test), \
    tm_als_sample(&s,c0,c1,&value,write_test,clock_test))
#define activate(enabled) tm_als_activate(&s,enabled,write_test,clock_test)

int main(void)
{
    float value = -1;
    struct tm_nominal_als s;
    tm_als_init(&s,-1);
    activate(1); assert(!sample(1000,200) && n==0);
    tm_als_init(&s,0x38); activate(1); assert(!sample(1000,200) && n==0);
    tm_als_init(&s,0x39); assert(!sample(1000,200) && n==0);
    activate(1); assert(n==4 && s.gain==2); check_restart(0,2);
    time_ns=TM_ALS_SETTLE_NS-1; assert(!sample(16000,3200));
    ++time_ns; assert(sample(16000,3200) && fabs(value-3711.641)<0.02);
    assert(n==4); /* Mid-range valid, no write. */
    assert(sample(16000,15000) && fabs(value-3711.641)<0.02);
    assert(!sample(12,2)); assert(n==8); check_restart(4,3);
    time_ns+=TM_ALS_SETTLE_NS; assert(!sample(37887,5000));
    assert(n==12); check_restart(8,0);
    time_ns+=TM_ALS_SETTLE_NS; assert(sample(1000,200));
    assert(fabs(value-3711.641)<0.02); /* Same lux at the 1x gain, 16x fewer counts. */
    assert(sample(37887,5000) && value==1000000.0f);
    activate(0); assert(!sample(4,0) && n==12);
    /* Change cannot finish after a failed control write; no guessed gain or reading. */
    fail_reg=15; fails_left=3;
    activate(1); assert(s.pending && n==17 && s.gain==0);
    assert(trace[14].reg==15 && trace[15].reg==15 && trace[16].reg==15);
    assert(!sample(1000,200)); assert(!s.pending && s.gain==2 && n==21);
    check_restart(17,2);
    assert(!sample(1000,200)); time_ns+=TM_ALS_SETTLE_NS;
    assert(sample(16000,3200) && fabs(value-3711.641)<0.02);
    fail_reg=1; fails_left=3; activate(1); assert(s.pending);
    unsigned stopped=n; activate(0);
    assert(!sample(1,0) && n==stopped && !s.pending);
    puts("Nominal controller: identity, inactive, 16x activation, gain/settle, IR history, bounds and retry/cancel passed.");
    return 0;
}
