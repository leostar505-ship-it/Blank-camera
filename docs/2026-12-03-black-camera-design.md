# Black Camera: design (approved 2026-12-03)

## Intent
WhatsApp only allows screensharing inside a video call, which needs a camera. Provide a lightweight fake camera on a Windows 11 PC that shows plain black.

## Goals and non-goals
- Goal: WhatsApp lists it, a video call and screenshare work, and it survives a reboot with nothing to launch.
- Not included: window, tray icon, settings, effects, audio, image or video input.

## Constraints
- Windows 11. The PC runs AtlasOS, so camera services may be disabled.
- Admin rights needed once, to install.
- No code comments. Detailed commit messages.

## Approaches
- A, Windows 11 virtual camera (chosen): appears as a normal camera with nothing left open; fiddlier to write.
- B, DirectShow filter: simpler, but WhatsApp may ignore it.
- C, existing tool: nothing to build, but heavier, with mixed results.

## How
- Small C++ DLL producing black frames, starting at 640x480, 15 fps.
- Tiny installer registers it as "Black Camera", with a matching uninstall.
- New GitHub repo `black-camera`, built by GitHub Actions (Claude's call).

## Order
1. Check Windows version and camera services.
2. Throwaway test with a sample virtual camera in a real WhatsApp call. Stop and rethink if it is not detected.
3. Build camera and installer.
4. Test call, screenshare, reboot, uninstall.

## Risk
WhatsApp detecting this camera type is unverified until step 2.
