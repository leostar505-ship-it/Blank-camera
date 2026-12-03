# Black Camera Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A Windows 11 virtual camera called "Black Camera" that outputs only black.

**Architecture:** A COM media source DLL, loaded by Windows Camera Frame Server, produces the frames. A console installer copies it to Program Files, registers it, and creates a system-lifetime virtual camera.

**Tech Stack:** C++20, Media Foundation (`MFCreateVirtualCamera`), CMake, MSVC, GitHub Actions `windows-latest`.

**Spec:** `2026-12-03-black-camera-design.md`

## Global Constraints
- Windows 11 only (build 22000 or later).
- Camera name: `Black Camera`. Format: NV12, 640x480, 15 fps.
- No window, tray icon, settings, audio, or image/video input.
- No code comments. Detailed commit messages, with no Co-Authored-By or Claude-Session lines.
- Repo: `black-camera`.

## Review Focus
- Install run twice: succeeds, still exactly one camera.
- Uninstall when not installed: exits 0 with a clear message.
- Run without admin: clear message, nothing half-installed.
- Two apps open the camera, or one closes and reopens it: both get frames, no hang.
- Uninstall while a call is using the camera: reports the locked file and says to close the app and retry.

---

### Task 1: Check the PC
**Files:** Create `scripts/check.ps1`
**Produces:** a pass/fail report for Windows build and camera services.

- [ ] Print `[Environment]::OSVersion.Version.Build`; pass if 22000 or higher.
- [ ] Print status and start type of services `FrameServer` and `FrameServerMonitor`; fail if missing or Disabled. Change nothing.
- [ ] Leo runs it and sends the output. If a service is Disabled, agree the fix with him before changing it.
- [ ] Commit.

### Task 2: Throwaway WhatsApp test (gate)
**Files:** Create `.github/workflows/spike.yml`

- [ ] Check the licence and README of `github.com/smourier/VCamSample`.
- [ ] Workflow builds it from a pinned commit (x64 Release) and uploads the DLL and exe.
- [ ] Leo follows the sample's README to register and run it.
- [ ] Pass: WhatsApp lists the camera, a video call connects, screenshare works.
- [ ] Remove the sample and delete the workflow. If it failed, **stop** and return to design.

### Task 3: Black frame source
**Files:** Create `CMakeLists.txt`, `src/frame.h`, `src/frame.cpp`, `src/source.h`, `src/source.cpp`, `src/dll.cpp`, `src/guids.h`, `tests/frame_test.cpp`, `tests/source_test.cpp`, `.github/workflows/build.yml`

**Produces:** `void FillBlackNV12(uint8_t* data, size_t stride, uint32_t width, uint32_t height)`; `CLSID_BlackCamera` in `guids.h`; `BlackCamera.dll` exporting `DllGetClassObject`, `DllCanUnloadNow`, `DllRegisterServer`, `DllUnregisterServer`.

- [ ] Write `frame_test`: for a 640x480 buffer with stride 704, every visible Y byte is `16`, every visible UV byte is `128`, padding bytes are untouched.
- [ ] Run `ctest` in CI; expect FAIL.
- [ ] Implement `FillBlackNV12`; expect PASS.
- [ ] Write `source_test`: load the DLL's class factory directly, activate the source, assert one stream with NV12 640x480 at 15/1, start it, read 30 samples with increasing timestamps; stop, restart, read again.
- [ ] Run; expect FAIL.
- [ ] Implement the CLSID object as `IMFActivate`, returning a source with `IMFMediaSourceEx`, `IMFGetService`, `IKsControl`, and a stream with `IMFMediaStream2`. Pace samples at 15 fps with no busy-waiting. Link the C runtime statically.
- [ ] Run; expect PASS. Commit.

### Task 4: Installer
**Files:** Create `src/installer.cpp`, `tests/install_test.ps1`; modify `CMakeLists.txt`, `build.yml`

**Consumes:** `CLSID_BlackCamera`, the DLL exports.
**Produces:** `BlackCamera.exe install` and `BlackCamera.exe uninstall`; exit 0 on success, 1 on failure.

- [ ] Write `install_test.ps1` covering install, install again, uninstall, uninstall again (all exit 0), and no leftover files or registry keys.
- [ ] Install: require admin; copy the DLL to `%ProgramFiles%\BlackCamera\`; register under HKLM; call `MFCreateVirtualCamera` with `SoftwareCameraSource`, lifetime `System`, access `AllUsers`, then `Start`.
- [ ] Uninstall: `Remove` the camera, unregister, delete the folder. Handle the locked-file case from Review Focus.
- [ ] Without admin: print `Run this as administrator.` and exit 1.
- [ ] CI uploads `BlackCamera.zip` (exe and DLL). If the CI machine cannot create a camera, run that part of the test on Leo's PC.
- [ ] Commit.

### Task 5: Real-world check
**Files:** Create `README.md` (install, uninstall, troubleshooting)

- [ ] Install on Leo's PC; confirm one `Black Camera` in WhatsApp.
- [ ] WhatsApp video call plus screenshare.
- [ ] Reboot; call again without launching anything.
- [ ] Open it in two apps, then close and reopen one.
- [ ] Run uninstall during a call, then after it; camera disappears.
- [ ] Commit and push.
