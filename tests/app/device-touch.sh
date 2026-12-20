# sh tests/app/device-touch.sh: deliver Android MotionEvents to Input.TOUCH on the RG DS.
# No APK install. Set ANDROID_SERIAL when several devices are connected.
set -eu
cd "$(dirname "$0")/../.."
sdk=${ANDROID_SDK:-$HOME/Tools/android-sdk}
adb=$sdk/platform-tools/adb
jar=$sdk/platforms/android-34/android.jar
bin=$sdk/ndk/27.2.12479018/toolchains/llvm/prebuilt/linux-x86_64/bin
d=${BUILD:-build}/device-touch
mkdir -p "$d/classes"
src=app/src/dev/okarina/app
javac --release 11 -Xlint:-options -cp "$jar" -d "$d/classes" "$src/Input.java" "$src/Pad.java" tests/app/TouchTest.java
"$sdk/build-tools/35.0.0/d8" --min-api 34 --lib "$jar" --output "$d" "$d"/classes/dev/okarina/app/*.class
cat >"$d/exports" <<'MAP'
{ global: Java_dev_okarina_app_Input_touch; Java_dev_okarina_app_Input_cancelTouch;
          Java_dev_okarina_app_TouchTest_*; local: *; };
MAP
"$bin/aarch64-linux-android34-clang++" -std=c++20 -O1 -shared -fPIC -ffunction-sections -fdata-sections \
  -Wl,--gc-sections,--version-script="$d/exports",--no-undefined -fno-exceptions -fno-rtti \
  -Iapp/jni -Iruntime/pica -Iruntime/pica/replay -Iromtool/src -DROMTOOL_NO_MAIN \
  -o "$d/probe.so" tests/app/device_touch.cpp app/jni/input.cpp app/jni/input_core.cpp app/linux/text.cpp -static-libstdc++
dir=$("$adb" shell mktemp -d /data/local/tmp/okarina-touch.XXXXXX)
trap '"$adb" shell "rm -f $dir/classes.dex $dir/probe.so && rmdir $dir"' EXIT
"$adb" push "$d/classes.dex" "$d/probe.so" "$dir/"
"$adb" shell "cd $dir && chmod 444 classes.dex && CLASSPATH=$dir/classes.dex app_process /system/bin dev.okarina.app.TouchTest $dir/probe.so"
