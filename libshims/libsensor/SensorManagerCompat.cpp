#include <sensor/SensorEventQueue.h>
#include <sensor/SensorManager.h>

namespace android {

// slim_daemon (64) and mm-qcamera-daemon via libmot_sensorlistener (32) use the two-argument C++ ABI from before attribution tags.
sp<SensorEventQueue> createLegacyEventQueue(SensorManager* manager, String8 packageName, int mode)
    asm("_ZN7android13SensorManager16createEventQueueENS_7String8Ei");

sp<SensorEventQueue> createLegacyEventQueue(SensorManager* manager, String8 packageName, int mode) {
    return manager->createEventQueue(packageName, mode, String16(""));
}

}  // namespace android
