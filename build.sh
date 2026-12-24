#!/bin/sh
# Mantra Resonance: built ONLY by GitHub Actions (.github/workflows/build.yml). Never run on the Mac.
set -e
cd "$(dirname "$0")"
V=$(cat VERSION)
NAME="Mantra Resonance"
B="build/$NAME.component"
rm -rf build
mkdir -p "$B/Contents/MacOS" build/obj
SDK=build/AudioUnitSDK
git clone -q --depth 1 --branch AudioUnitSDK-1.4.0 https://github.com/apple/AudioUnitSDK.git "$SDK"
FLAGS="-std=c++2b -O2 -arch arm64 -mmacosx-version-min=13.0 -I$SDK/include -Iplugin -DMR_VERSION=$V $(if [ -s DIAG ]; then echo -DMR_DIAG=1; fi) -Wno-unknown-warning-option -Wno-function-effects -Wno-deprecated-declarations"
# 1. the core alone, tested before anything else
# (for the runner's own processor: an Intel runner cannot run an arm64 test; the plugin itself is always arm64)
clang++ $(echo "$FLAGS" | sed "s/-arch arm64/-arch $(uname -m)/") -o build/core_test tests/core_test.cpp
./build/core_test
# 2. the Audio Unit
for f in AUBase AUBuffer AUBufferAllocator AUEffectBase AUInputElement AUOutputElement AUPlugInDispatch AUScopeElement ComponentBase; do
  clang++ $FLAGS -c "$SDK/src/AudioUnitSDK/$f.cpp" -o "build/obj/$f.o"
done
clang++ $FLAGS -fobjc-arc -c plugin/ResonanceAU.mm -o build/obj/ResonanceAU.o
clang++ -arch arm64 -mmacosx-version-min=13.0 -bundle -o "$B/Contents/MacOS/$NAME" build/obj/*.o \
  -framework AudioToolbox -framework AudioUnit -framework CoreAudio -framework CoreFoundation -framework CoreMIDI -framework Cocoa
sed -e "s/__VERSION__/$V/g" -e "s/__AUVERSION__/$((V * 65536))/g" plugin/Info.plist > "$B/Contents/Info.plist"
printf 'BNDLMntr' > "$B/Contents/PkgInfo"
codesign --force -s "${SIGN:-Mantra Apps}" "$B"
echo "built $B (v$V)"
# 3. Apple's validator on the runner (report only: the runner has no audio device guarantees)
mkdir -p "$HOME/Library/Audio/Plug-Ins/Components"
cp -R "$B" "$HOME/Library/Audio/Plug-Ins/Components/"
killall -9 AudioComponentRegistrar 2>/dev/null || true
(auval -v aufx MRes Mntr 2>&1 | tail -25) || echo "auval did not pass on the runner (report only)"
