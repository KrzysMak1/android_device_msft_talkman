#pragma once
#include <stdio.h>
#define ALOG_STUB(...) do { if (0) printf(__VA_ARGS__); } while (0)
#define ALOGV ALOG_STUB
#define ALOGD ALOG_STUB
#define ALOGI ALOG_STUB
#define ALOGW ALOG_STUB
#define ALOGE ALOG_STUB
