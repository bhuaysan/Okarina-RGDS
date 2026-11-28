// A host stand-in for <jni.h> (round 105): the types app/jni/*.cpp name and the two JNIEnv calls
// they make. A jstring here is the C string itself, so a test passes text straight through the
// app's JNI entry points (tests/app/t_app.cpp).
#pragma once

#include <stdint.h>

typedef int32_t jint;
typedef int64_t jlong;
typedef float jfloat;
typedef uint8_t jboolean;
typedef struct _jobject* jobject;
typedef jobject jclass;
typedef struct _jstring* jstring;

#define JNIEXPORT __attribute__((visibility("default")))
#define JNICALL

struct _JNIEnv {
  const char* GetStringUTFChars(jstring s, jboolean*) { return reinterpret_cast<const char*>(s); }
  void ReleaseStringUTFChars(jstring, const char*) {}
  // Round 118 (Main.ended): the text itself, as above; valid while the app keeps it.
  jstring NewStringUTF(const char* s) { return reinterpret_cast<jstring>(const_cast<char*>(s)); }
};
typedef _JNIEnv JNIEnv;
