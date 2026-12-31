# Rambacy Vision 1.0

LED spectrum, 8-band EQ, stereo field, VU and loudness metering, and track-clash detection. VST3 and AU, macOS 11+ (Apple Silicon).

## Kick and bass in one minute
1. Put Rambacy Vision **last** on the kick, the bass and any other track you want compared. Use the same format (VST3) everywhere.
2. In each one, set **This track** (Kick, Bass, Lead...).
3. Play. Clashes show in red with the exact frequency.
4. On the track that should give way (usually the bass), choose **Compare this track with: Kick**, then press **FIX THIS TRACK** (adds normal, editable bands that duck only when the kick hits) or switch on **AUTO UNMASK** (follows the clashes by itself).
5. An instance set to **Master** lists the clashes between all the other tracks.

For exports with sample-accurate ducking, use Ableton's sidechain: route the kick into the plugin's sidechain and choose **Sidechain input**. Direct track link can be up to one audio buffer late.

## Monitor strip
Press **STRIP** (best on the Master instance). A long bar opens and stays on top of Ableton, even with the plugin window closed, and returns with the project.
Drag to move, drag the edges to resize, double-click to snap to the bottom of the screen. The **...** button sets height, position and which meters to show. It hides when you switch to another app.
It floats over Ableton, so it covers what is underneath; it is not part of Ableton's own device panel.

## EQ
Double-click: add / remove a band. Drag: frequency and gain. Shift: fine. Wheel: Q. Alt-drag: duck depth. Right-click: type and channel (Stereo, Mid, Side, Left, Right). Click a knob's value to type it.

## Stereo field
Width for low, mid and high, plus **Mono <**. Only the side signal is processed, so the mono sum never changes. Strip colours: green = safe, cyan = wide, red = out of phase.

## Building
`cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build --config Release`. Tests: add `-DVISION_TESTS=ON`.
Uses JUCE 8 (check its licence terms before selling) and the Inter typeface (SIL Open Font License).
