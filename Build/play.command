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
"$ADB" shell "mkdir -p $DIR && echo '../../../RustTide/RustTide.uproject -dpcvars=Android.EnableHardwareKeyboard=1,r.ScreenPercentage=100,r.Mobile.AntiAliasing=2,r.Mobile.AmbientOcclusion=1,r.ShadowQuality=5,r.Shadow.CSM.MaxMobileCascades=3,r.Shadow.MaxCSMResolution=2048,r.Shadow.DistanceScale=1.0' > $DIR/UECommandLine.txt"
"$ADB" shell am force-stop $PKG
"$ADB" shell monkey -p $PKG -c android.intent.category.LAUNCHER 1 > /dev/null 2>&1

cat <<'TXT'

Игра запущена в окне эмулятора. Кликни по окну эмулятора, чтобы клавиши шли в игру.

  Верфь:  1 2 3 — выбрать машину,  Enter — в бой  (или просто кликай по карточкам и кнопке)
  Бой:    W S — газ и задний ход      A D — поворот корпуса
          стрелки — обзор и прицел    пробел — огонь
          Shift — снайперский прицел  V — вид из люка
  Мышью тоже можно: зажать в правой части экрана и вести — обзор, кнопки ОГОНЬ / ПРИЦЕЛ / ВИД — на экране.

Чтобы выключить — закрой окно эмулятора. Это окно терминала можно закрыть.
TXT
