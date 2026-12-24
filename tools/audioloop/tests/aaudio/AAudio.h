#ifndef MOCK_AAUDIO_H
#define MOCK_AAUDIO_H
#include <stdint.h>
typedef int32_t aaudio_result_t;
typedef int32_t aaudio_direction_t;
typedef struct { int dir; } AAudioStreamBuilder;
typedef struct { int dir, reads, writes; } AAudioStream;
enum { AAUDIO_OK=0, AAUDIO_DIRECTION_OUTPUT=0, AAUDIO_DIRECTION_INPUT=1, AAUDIO_FORMAT_PCM_FLOAT=2, AAUDIO_USAGE_MEDIA=1, AAUDIO_INPUT_PRESET_UNPROCESSED=9 };
aaudio_result_t AAudio_createStreamBuilder(AAudioStreamBuilder **b);
aaudio_result_t AAudioStreamBuilder_delete(AAudioStreamBuilder *b);
void AAudioStreamBuilder_setDirection(AAudioStreamBuilder *b, aaudio_direction_t d);
void AAudioStreamBuilder_setSampleRate(AAudioStreamBuilder *b, int v);
void AAudioStreamBuilder_setChannelCount(AAudioStreamBuilder *b, int v);
void AAudioStreamBuilder_setFormat(AAudioStreamBuilder *b, int v);
void AAudioStreamBuilder_setUsage(AAudioStreamBuilder *b, int v);
void AAudioStreamBuilder_setInputPreset(AAudioStreamBuilder *b, int v);
aaudio_result_t AAudioStreamBuilder_openStream(AAudioStreamBuilder *b, AAudioStream **s);
const char *AAudio_convertResultToText(aaudio_result_t r);
aaudio_result_t AAudioStream_requestStart(AAudioStream *s);
aaudio_result_t AAudioStream_requestStop(AAudioStream *s);
aaudio_result_t AAudioStream_read(AAudioStream *s, void *b, int32_t n, int64_t t);
aaudio_result_t AAudioStream_write(AAudioStream *s, const void *b, int32_t n, int64_t t);
int32_t AAudioStream_getDeviceId(AAudioStream *s);
int32_t AAudioStream_getSampleRate(AAudioStream *s);
int32_t AAudioStream_getChannelCount(AAudioStream *s);
int32_t AAudioStream_getFormat(AAudioStream *s);
aaudio_result_t AAudioStream_close(AAudioStream *s);
#endif
