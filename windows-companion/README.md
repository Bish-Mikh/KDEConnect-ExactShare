# Windows Share-Only Companion (`KDEConnectSend` + Native `SnoreToast`)

Lightweight native Win32 C++ companion tools for standalone share-only `kdeconnectd.exe` + `kdeconnect-cli.exe` (**zero extra background daemons**).

## Included Tools
1. **`KDEConnectSend.cpp` (`KDEConnectSend-x64.exe`)**: Fast Win32 SendTo picker UI. Copies raw `.lnk` bytes to a temporary `<name>.lnk.kdekeep` file (no zipping) so Qt doesn't fail or dereference Windows shortcuts; the patched Android APK strips `.kdekeep` on arrival.
2. **`SnoreToast.cpp` (`SnoreToast-x64.exe`)**: Native dark-mode Win32 drop-in replacement for KDE's `SnoreToast.exe` (0 MB RAM at idle — spawned on-demand by `kdeconnectd.exe` only when a pairing request or notification arrives). Bypasses Windows 11 Action Center / COM CLSID bugs so **Accept / Reject** pairing popups always appear and work reliably.
3. **`kde_share.py`**: Minimal launcher that starts `dbus-daemon.exe` + `kdeconnectd.exe` with `PATH` including the standalone folder and enforces share-only plugins.

## Setup Notes
- Place `SnoreToast.exe` next to `kdeconnectd.exe` (and ensure the folder is on `PATH`).
- Place `kdeconnect.notifyrc` in `<standalone_dir>\data\knotifications6\kdeconnect.notifyrc` (Qt6 on Windows reads `<appDir>\data\knotifications6\`, not `XDG_DATA_DIRS`).

## Build (MSVC x64)
```bat
rc.exe /nologo /fo KDEConnectSend.res KDEConnectSend.rc
cl.exe /nologo /O2 /EHsc /MT /W3 KDEConnectSend.cpp KDEConnectSend.res /Fe:KDEConnectSend.exe /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib shell32.lib dwmapi.lib advapi32.lib
cl.exe /nologo /O2 /EHsc /MT /W3 SnoreToast.cpp /Fe:SnoreToast.exe /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib shell32.lib dwmapi.lib
```
