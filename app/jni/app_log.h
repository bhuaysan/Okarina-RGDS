// The app's log line (ROADMAP item 147, D63): the portable core (app.cpp) logs through app_log,
// which the platform defines - on Android the glue hands each line to liblog with the tag
// "OOT3D"; the host tests reach the same glue over tests/app/fake (liblog's stand-in keeps every
// line). One line per call, without a trailing newline, formatted as printf does.
#ifndef APP_JNI_APP_LOG_H
#define APP_JNI_APP_LOG_H

void app_log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

#define LOG(...) app_log(__VA_ARGS__)

#endif  // APP_JNI_APP_LOG_H
