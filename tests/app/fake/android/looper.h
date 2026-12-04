// A host stand-in for the NDK's <android/looper.h> (ROADMAP item 128): the calls app/jni/motion.cpp
// makes, with the NDK's names, values and meanings (ALooper_addFd returns 1 when added;
// ALooper_pollOnce returns the ident of a ready fd, or ALOOPER_POLL_TIMEOUT). The fake
// (tests/app/fake_sensor.cpp) polls the fds a thread's looper has with poll(2).
#pragma once

struct ALooper;
typedef struct ALooper ALooper;
typedef int (*ALooper_callbackFunc)(int fd, int events, void* data);

enum { ALOOPER_POLL_WAKE = -1, ALOOPER_POLL_CALLBACK = -2, ALOOPER_POLL_TIMEOUT = -3,
       ALOOPER_POLL_ERROR = -4 };
enum { ALOOPER_EVENT_INPUT = 1 << 0 };

ALooper* ALooper_prepare(int opts);
int ALooper_addFd(ALooper* looper, int fd, int ident, int events, ALooper_callbackFunc callback,
                  void* data);
int ALooper_removeFd(ALooper* looper, int fd);
int ALooper_pollOnce(int timeoutMillis, int* outFd, int* outEvents, void** outData);
