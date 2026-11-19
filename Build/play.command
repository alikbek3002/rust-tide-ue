#!/bin/zsh
# Запуск «Ржавого прилива» на маке: эмулятор Android + игра. Закрой окно эмулятора, чтобы всё выключить.
export ANDROID_SDK_ROOT="$HOME/Library/Android/sdk" ANDROID_HOME="$HOME/Library/Android/sdk"
ADB="$ANDROID_HOME/platform-tools/adb"
APK="$HOME/Developer/rust-tide-ue/Build/RustTide-arm64.apk"
PKG=com.rusttide.game
DIR=/sdcard/Android/data/$PKG/files/UnrealGame/RustTide

echo "Ржавый прилив: запускаю эмулятор (первый запуск ~1 минута)…"
if ! "$ADB" devices | grep -q "emulator-.*device"; then
  nohup "$ANDROID_HOME/emulator/emulator" -avd rt -no-snapshot -no-boot-anim -gpu host -feature Vulkan > "$HOME/Library/Android/emulator.log" 2>&1 &
fi
"$ADB" wait-for-device
until [ "$("$ADB" shell getprop sys.boot_completed 2>/dev/null | tr -d '\r')" = "1" ]; do sleep 2; done

NEW=$(md5 -q "$APK")
OLD=$("$ADB" shell cat /sdcard/rt_apk.md5 2>/dev/null | tr -d '\r')
if [ "$NEW" != "$OLD" ]; then
  echo "Ставлю свежую версию игры…"
  "$ADB" install -r -g "$APK" && "$ADB" shell "echo $NEW > /sdcard/rt_apk.md5"
fi
"$ADB" shell "mkdir -p $DIR && echo '../../../RustTide/RustTide.uproject' > $DIR/UECommandLine.txt"
"$ADB" shell am force-stop $PKG
"$ADB" shell monkey -p $PKG -c android.intent.category.LAUNCHER 1 > /dev/null 2>&1

cat <<'TXT'

Игра запущена в окне эмулятора.

  Клик по экрану — начать
  W S — газ и задний ход      A D — поворот корпуса
  Зажать мышь в правой части экрана и вести — обзор и прицел
  Пробел — огонь      Shift — снайперский прицел      V — вид из люка
  T — следующая фаза прилива

Чтобы выключить — закрой окно эмулятора. Это окно терминала можно закрыть.
TXT
