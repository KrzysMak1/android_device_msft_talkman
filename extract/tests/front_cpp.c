/* SPDX-License-Identifier: Apache-2.0 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/system_properties.h>
#include <android/log.h>

extern void *load_chromatix(void);

int __system_property_get(const char *name, char *value)
{
    const char *setting = getenv(name);
    if (!setting || strlen(setting) >= PROP_VALUE_MAX)
        return 0;
    strcpy(value, setting);
    return strlen(value);
}

int __android_log_print(int priority, const char *tag, const char *format, ...)
{
    (void)priority;
    (void)tag;
    (void)format;
    return 0;
}

int main(void)
{
    void *block = load_chromatix();
    return block != load_chromatix() || fwrite(block, 1, 0x884c, stdout) != 0x884c;
}
