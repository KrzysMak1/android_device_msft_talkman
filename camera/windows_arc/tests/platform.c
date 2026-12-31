/* Host Android property and log calls only. */
#include <stdio.h>
#include <stdlib.h>
#include <sys/system_properties.h>
int __system_property_get(const char *name, char *out)
{
    const char *v = getenv(name);
    return snprintf(out, PROP_VALUE_MAX, "%s", v ? v : "");
}
int __android_log_print(int priority, const char *tag, const char *fmt, ...)
{
    (void)priority;
    (void)tag;
    (void)fmt;
    return 0;
}
