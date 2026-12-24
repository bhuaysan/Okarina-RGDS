#pragma once
// The attachments are in guest orientation. Both screens share the 240 axis.
#ifdef __ANDROID__
#ifdef __cplusplus
extern "C" {
#endif
extern int PanelScale;
const char *play_option(const char *name);
int play_cancelled(void);
#ifdef __cplusplus
}
#endif
#else
enum { PanelScale = 2 };
#define play_option getenv
#define play_cancelled() 0
#endif
