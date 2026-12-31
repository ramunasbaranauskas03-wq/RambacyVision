#!/bin/bash
cd "$(dirname "$0")"
V="$HOME/Library/Audio/Plug-Ins/VST3"; C="$HOME/Library/Audio/Plug-Ins/Components"
mkdir -p "$V" "$C"
rm -rf "$V/Rambacy Vision.vst3" "$C/Rambacy Vision.component"
cp -R "Rambacy Vision.vst3" "$V/" && cp -R "Rambacy Vision.component" "$C/" || { echo "Install failed."; exit 1; }
xattr -dr com.apple.quarantine "$V/Rambacy Vision.vst3" "$C/Rambacy Vision.component" 2>/dev/null
killall -9 AudioComponentRegistrar 2>/dev/null
echo "Rambacy Vision installed. In Ableton: Settings > Plug-Ins > Rescan."
