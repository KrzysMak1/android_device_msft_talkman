#ifndef TALKMAN_ARC_HDR_TEMPERATURE_H
#define TALKMAN_ARC_HDR_TEMPERATURE_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Shared only by the two sequential children of one HDR request. A ready
 * empty record also matters: the second render must keep the first one's T20. */
struct arc_hdr_temperature {
 int ready;
 int worker;
 char scalar[8];
 char frames[24];
};

static inline int arc_hdr_temperature_save(struct arc_hdr_temperature *sample,int worker)
{
 const char *scalar=getenv("TALKMAN_SENSOR_TEMP");
 const char *frames=getenv("TALKMAN_SENSOR_TEMP_FRAMES");
 if((scalar&&strlen(scalar)>=sizeof(sample->scalar))||
    (frames&&strlen(frames)>=sizeof(sample->frames)))return -1;
 snprintf(sample->scalar,sizeof(sample->scalar),"%s",scalar?scalar:"");
 snprintf(sample->frames,sizeof(sample->frames),"%s",frames?frames:"");
 sample->worker=worker;
 sample->ready=1;
 return 0;
}

static inline int arc_hdr_temperature_restore(const struct arc_hdr_temperature *sample)
{
 if(unsetenv("TALKMAN_SENSOR_TEMP")||unsetenv("TALKMAN_SENSOR_TEMP_FRAMES"))return -1;
 if(sample->scalar[0]&&setenv("TALKMAN_SENSOR_TEMP",sample->scalar,1))return -1;
 if(sample->frames[0]&&setenv("TALKMAN_SENSOR_TEMP_FRAMES",sample->frames,1))return -1;
 return 0;
}

#endif
