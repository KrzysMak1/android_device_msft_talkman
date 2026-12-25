/* Host-only synthetic API responses. No device or audio backend. */
#include <aaudio/AAudio.h>
#include <stdlib.h>
#include <string.h>
static int is(const char *v) {const char *p=getenv("SCENARIO");return p && !strcmp(p,v);}
aaudio_result_t AAudio_createStreamBuilder(AAudioStreamBuilder **b) {*b=calloc(1,sizeof(**b));return *b?0:-1;}
aaudio_result_t AAudioStreamBuilder_delete(AAudioStreamBuilder *b) {free(b);return 0;}
void AAudioStreamBuilder_setDirection(AAudioStreamBuilder *b, aaudio_direction_t d){b->dir=d;}
#define SETTER(n) void AAudioStreamBuilder_set##n(AAudioStreamBuilder *b,int v){(void)b;(void)v;}
SETTER(SampleRate) SETTER(ChannelCount) SETTER(Format) SETTER(Usage) SETTER(InputPreset)
aaudio_result_t AAudioStreamBuilder_openStream(AAudioStreamBuilder *b, AAudioStream **s){*s=calloc(1,sizeof(**s));if(!*s)return -1;(*s)->dir=b->dir;return 0;}
const char *AAudio_convertResultToText(aaudio_result_t r){(void)r;return "synthetic failure";}
aaudio_result_t AAudioStream_requestStart(AAudioStream *s){return (s->dir==AAUDIO_DIRECTION_INPUT&&is("start-in"))||(s->dir==AAUDIO_DIRECTION_OUTPUT&&is("start-out"))?-1:0;}
aaudio_result_t AAudioStream_requestStop(AAudioStream *s){(void)s;return 0;}
aaudio_result_t AAudioStream_read(AAudioStream *s,void *b,int32_t n,int64_t t){(void)t;s->reads++;memset(b,0,n*sizeof(float));if(is("partial-quiet")&&s->reads==1)return n/2;if(is("partial-tone")&&s->reads==101)return n/2;return n;}
aaudio_result_t AAudioStream_write(AAudioStream *s,const void *b,int32_t n,int64_t t){(void)b;(void)t;s->writes++;if(is("partial-write")&&s->writes==1)return n/2;if(is("write-error")&&s->writes==1)return -1;return n;}
int32_t AAudioStream_getDeviceId(AAudioStream *s){return s->dir;}
int32_t AAudioStream_getSampleRate(AAudioStream *s){(void)s;return is("sample-rate")?44100:48000;}
int32_t AAudioStream_getChannelCount(AAudioStream *s){(void)s;return is("channel-count")?2:1;}
int32_t AAudioStream_getFormat(AAudioStream *s){(void)s;return is("format")?1:AAUDIO_FORMAT_PCM_FLOAT;}
aaudio_result_t AAudioStream_close(AAudioStream *s){free(s);return 0;}
