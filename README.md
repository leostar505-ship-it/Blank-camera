# Black Camera

A Windows 11 virtual camera that shows only black, so apps that need a camera (such as WhatsApp screensharing) have one.

## Install

Extract the zip, then in PowerShell as administrator, from that folder:

```
.\BlackCamera.exe install
```

Nothing needs to stay open. Restart apps that were already running.

## Uninstall

```
.\BlackCamera.exe uninstall
```

## Troubleshooting

- "Camera file is still in use": close apps using the camera, or restart, then run uninstall again.
- Not listed: fully quit the app, including from the system tray, and reopen it.
