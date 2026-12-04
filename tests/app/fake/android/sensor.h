// A host stand-in for the NDK's <android/sensor.h> (ROADMAP item 128): the calls, types and
// constants app/jni/motion.cpp uses, with the NDK's names and values (ASENSOR_TYPE_ACCELEROMETER
// 1, ASENSOR_TYPE_GYROSCOPE 4; an event's rates in data[0..2], its time in ns in timestamp). The
// fake (tests/app/fake_sensor.cpp) delivers the events a test pushes (fake.h) while the sensor
// is enabled, through an eventfd on the queue's looper.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#include <android/looper.h>

enum { ASENSOR_TYPE_ACCELEROMETER = 1, ASENSOR_TYPE_GYROSCOPE = 4 };

typedef struct ASensorEvent {
  int32_t version;
  int32_t sensor;
  int32_t type;
  int32_t reserved0;
  int64_t timestamp;
  union {
    float data[16];
  };
  uint32_t flags;
  int32_t reserved1[3];
} ASensorEvent;

struct ASensorManager;
typedef struct ASensorManager ASensorManager;
struct ASensorEventQueue;
typedef struct ASensorEventQueue ASensorEventQueue;
struct ASensor;
typedef struct ASensor ASensor;

ASensorManager* ASensorManager_getInstanceForPackage(const char* packageName);
ASensor const* ASensorManager_getDefaultSensor(ASensorManager* manager, int type);
ASensorEventQueue* ASensorManager_createEventQueue(ASensorManager* manager, ALooper* looper,
                                                   int ident, ALooper_callbackFunc callback,
                                                   void* data);
int ASensorManager_destroyEventQueue(ASensorManager* manager, ASensorEventQueue* queue);
int ASensorEventQueue_enableSensor(ASensorEventQueue* queue, ASensor const* sensor);
int ASensorEventQueue_disableSensor(ASensorEventQueue* queue, ASensor const* sensor);
int ASensorEventQueue_setEventRate(ASensorEventQueue* queue, ASensor const* sensor, int32_t usec);
ssize_t ASensorEventQueue_getEvents(ASensorEventQueue* queue, ASensorEvent* events, size_t count);
const char* ASensor_getName(ASensor const* sensor);
int ASensor_getMinDelay(ASensor const* sensor);
