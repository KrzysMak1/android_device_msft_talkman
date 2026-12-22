/* Compatibility for the legacy Clark camera daemon, not Android applications.
 * AOSP bionic before target26 returns ESRCH for a nonexistent pthread handle.
 * The old camera imglib cleanup expects that error path; new bionic aborts.
 * Do not stub pthreads or turn failures into success: keep real libc results.
 */
#include <android/api-level.h>
#include <android/log.h>
#include <dlfcn.h>
#include <string.h>
#include <stdlib.h>
#define LOG(...) __android_log_print(4,"TalkmanCameraCompat",__VA_ARGS__)
__attribute__((visibility("default"))) int talkman_camera_legacy_enable(void){
 void *lib=dlopen("/apex/com.android.runtime/lib/bionic/libdl_android.so",RTLD_NOW|RTLD_LOCAL);
 if(!lib){LOG("Cannot load bionic target compatibility: %s",dlerror());return -1;}
 void (*set_target)(int)=dlsym(lib,"android_set_application_target_sdk_version");
 if(!set_target){LOG("No bionic target compatibility setter");return -2;}
 int prior=android_get_application_target_sdk_version();set_target(25);
 int now=android_get_application_target_sdk_version();LOG("Legacy daemon target %d -> %d; real pthread error handling retained",prior,now);
 return now==25?0:-3;
}
__attribute__((constructor)) static void initialize(void){
 if(!strcmp(getprogname(),"mm-qcamera-daemon"))talkman_camera_legacy_enable();
}
