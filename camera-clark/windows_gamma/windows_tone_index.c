#include <dlfcn.h>
#include <sys/system_properties.h>

#include "windows_tone_index.h"

int talkman_tone_sample(unsigned profile, uint32_t session, const struct tone_aec *aec,
                        uint64_t now, struct windows_tone_sample *out)
{
    char value[PROP_VALUE_MAX] = {0};
    __system_property_get(TALKMAN_TONE_INDEX_PROPERTY, value);
    if (value[0] != '1' || value[1] || profile > 1 || !session || !aec->frame)
        return 0;

    void *lib = dlopen("/vendor/lib/libtalkman_windows_af.so",
                       RTLD_NOW | RTLD_LOCAL | RTLD_NOLOAD);
    if (!lib)
        return 0;

    windows_tone_sample_fn get = dlsym(lib, "talkman_windows_aec_tone_sample_v1");
    struct windows_tone_sample sample = {0};
    int valid = get && !get(profile, session, aec->frame, &sample) &&
        tone_index_valid(&sample, profile, session, aec, now);
    dlclose(lib);
    if (valid)
        *out = sample;
    return valid;
}
