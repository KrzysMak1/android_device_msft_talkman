/* talkman_audioloop: speaker -> microphone loopback check (development tool, not in the ROM).
 * Records 1 s of silence, then plays a 1 kHz tone (amplitude 0.5) for 2 s while recording.
 * Prints RMS and the 1 kHz Goertzel level for both windows. Uses the media stream volume. */
#include <aaudio/AAudio.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SR 48000
static float goertzel(const float *x, int n, float f) {
    float k = 2.0f * cosf(2.0f * (float)M_PI * f / SR), s1 = 0, s2 = 0;
    for (int i = 0; i < n; i++) { float s0 = x[i] + k * s1 - s2; s2 = s1; s1 = s0; }
    float p = s1 * s1 + s2 * s2 - k * s1 * s2;
    return 10.0f * log10f(p / ((float)n * n / 4.0f) + 1e-20f);
}
static float rms_db(const float *x, int n) {
    double a = 0; for (int i = 0; i < n; i++) a += x[i] * x[i];
    return 10.0f * log10f((float)(a / n) + 1e-20f);
}
static AAudioStream *open_stream(aaudio_direction_t dir) {
    AAudioStreamBuilder *b; AAudioStream *s = NULL;
    if (AAudio_createStreamBuilder(&b)) return NULL;
    AAudioStreamBuilder_setDirection(b, dir);
    AAudioStreamBuilder_setSampleRate(b, SR);
    AAudioStreamBuilder_setChannelCount(b, 1);
    AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_FLOAT);
    if (dir == AAUDIO_DIRECTION_OUTPUT) AAudioStreamBuilder_setUsage(b, AAUDIO_USAGE_MEDIA);
    else AAudioStreamBuilder_setInputPreset(b, getenv("PRESET") ? atoi(getenv("PRESET")) : AAUDIO_INPUT_PRESET_UNPROCESSED);
    aaudio_result_t r = AAudioStreamBuilder_openStream(b, &s);
    AAudioStreamBuilder_delete(b);
    if (r) { fprintf(stderr, "open %s: %s\n", dir ? "in" : "out", AAudio_convertResultToText(r)); return NULL; }
    return s;
}
int main(void) {
    AAudioStream *in = open_stream(AAUDIO_DIRECTION_INPUT), *out = open_stream(AAUDIO_DIRECTION_OUTPUT);
    if (!in || !out) return 1;
    const int quiet = SR, tone = 2 * SR, chunk = 480;
    float *rec = calloc(quiet + tone, sizeof(float)), buf[480];
    AAudioStream_requestStart(in);
    int got = 0;
    while (got < quiet) { int n = AAudioStream_read(in, rec + got, chunk, 1000000000LL); if (n <= 0) break; got += n; }
    AAudioStream_requestStart(out);
    double ph = 0; int played = 0;
    while (got < quiet + tone) {
        for (int i = 0; i < chunk; i++) { buf[i] = 0.5f * (float)sin(ph); ph += 2 * M_PI * 1000.0 / SR; }
        AAudioStream_write(out, buf, chunk, 1000000000LL); played += chunk;
        int n = AAudioStream_read(in, rec + got, chunk, 1000000000LL); if (n <= 0) break; got += n;
    }
    AAudioStream_requestStop(out); AAudioStream_requestStop(in);
    int skip = SR / 4; /* ignore the first 250 ms of the tone (output latency) */
    printf("quiet: rms %.1f dBFS, 1kHz %.1f dB\n", rms_db(rec, quiet), goertzel(rec, quiet, 1000));
    printf("tone:  rms %.1f dBFS, 1kHz %.1f dB (frames %d, out dev %d, in dev %d)\n",
           rms_db(rec + quiet + skip, got - quiet - skip), goertzel(rec + quiet + skip, got - quiet - skip, 1000),
           got, AAudioStream_getDeviceId(out), AAudioStream_getDeviceId(in));
    AAudioStream_close(out); AAudioStream_close(in);
    return 0;
}
