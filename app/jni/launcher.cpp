// The same panel renderer as BananaOS, targeting an Android software bitmap.
#include <android/bitmap.h>
#include <jni.h>

#include <algorithm>

#include "../linux/text.h"
#include "romcore.h"
#include "menu.h"

// Choose Vulkan or GLES in Java using the same settings the menu reads at startup.
extern "C" JNIEXPORT jintArray JNICALL Java_dev_okarina_app_Launcher_displaySettings(
    JNIEnv* env, jclass, jstring path, jboolean dds) {
  const char* name = env->GetStringUTFChars(path, nullptr);
  if (!name) return nullptr;
  menu::Settings settings;
  menu::load(name, &settings);
  env->ReleaseStringUTFChars(path, name);
  const auto& view = menu::kAndroidViews[menu::android_view(settings.view, dds)];
  const jint values[] = {view.resolution, view.full, settings.counter};
  jintArray result = env->NewIntArray(3);
  if (result) env->SetIntArrayRegion(result, 0, 3, values);
  return result;
}

extern "C" JNIEXPORT jstring JNICALL Java_dev_okarina_app_Launcher_identify(
    JNIEnv* env, jclass, jstring path) {
  const char* name = env->GetStringUTFChars(path, nullptr);
  if (!name) return nullptr;
  const auto check = romcore::identify(name);
  env->ReleaseStringUTFChars(path, name);
  return env->NewStringUTF(check.kind == romcore::Kind::ok ? check.region.c_str()
                                                           : romcore::kind_name(check.kind));
}

extern "C" JNIEXPORT jint JNICALL Java_dev_okarina_app_Launcher_flashDuration(JNIEnv*, jclass) {
  return text::kFlashMs;
}

// Return the action row height so hit testing follows the actual glyph size.
extern "C" JNIEXPORT jint JNICALL Java_dev_okarina_app_Launcher_paint(
    JNIEnv* env, jclass, jobject bitmap, jboolean top, jstring label,
    jint phase, jint done, jint total, jlong elapsed, jint finish) {
  AndroidBitmapInfo info{};
  void* pixels = nullptr;
  if (AndroidBitmap_getInfo(env, bitmap, &info) != ANDROID_BITMAP_RESULT_SUCCESS ||
      info.format != ANDROID_BITMAP_FORMAT_RGBA_8888 ||
      AndroidBitmap_lockPixels(env, bitmap, &pixels) != ANDROID_BITMAP_RESULT_SUCCESS)
    return 0;
  text::Canvas canvas{static_cast<uint32_t*>(pixels), int(info.width), int(info.height),
                      int(info.stride / 4)};
  const int scale = std::max(1, canvas.width / (top ? 240 : 165));
  const char* s = env->GetStringUTFChars(label, nullptr);
  if (s) {
    if (phase < 0) {
      text::draw(canvas, s, scale, canvas.height / 16, top ? 0xf0f0e8 : 0xf8d050, 0x182030);
    } else if (top) {
      const auto stage = phase == 1 ? text::Stage::Shaders : phase == 2 ? text::Stage::Pipelines
                       : phase == 3 ? text::Stage::Links : text::Stage::Materials;
      text::sword(canvas, {stage, unsigned(done), unsigned(total)}, elapsed, finish);
    } else {
      text::splash(canvas, s, elapsed);
    }
    env->ReleaseStringUTFChars(label, s);
    // text::Canvas is XRGB. The bitmap's bytes are R, G, B, A.
    for (int y = 0; y < canvas.height; ++y) {
      auto* row = canvas.px + y * canvas.stride;
      for (int x = 0; x < canvas.width; ++x) {
        const auto v = row[x];
        row[x] = 0xff000000u | ((v & 255) << 16) | (v & 0xff00) | ((v >> 16) & 255);
      }
    }
  }
  AndroidBitmap_unlockPixels(env, bitmap);
  return scale * text::kCellH;
}
