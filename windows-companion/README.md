# Windows Companion (`KDEConnectSend` + `KDEClipboardLiveSync` + Native `SnoreToast`)

Lightweight native Windows companion tools for standalone `kdeconnectd.exe` + `kdeconnect-cli.exe`.

## Included Tools
1. **`KDEConnectSend.cpp` (`KDEConnectSend-x64.exe`)**: Fast native Win32 SendTo picker UI. Copies raw `.lnk` bytes to a temporary `<name>.lnk.kdekeep` file (no zipping) so Qt doesn't fail or dereference Windows shortcuts; the patched Android APK strips `.kdekeep` on arrival.
2. **`KDEClipboardLiveSync.cs` (`KDEClipboardLiveSync-x64.exe`)** *(Optional)*: Event-driven (`AddClipboardFormatListener`, 0% idle CPU) live **Text + Image** clipboard sync from Windows to all currently paired & online Android devices.
   - **Text** syncs via `kdeconnect-cli --send-clipboard` (with `autoShare=false` in daemon config so `kdeconnectd` never syncs behind the watcher's back).
   - **Images** sync via reserved `__kdeclip_img_<ts>.png` transfer, which the patched Android APK intercepts into app cache and places directly into the **Android system clipboard** (`FileProvider` + `ClipData.newUri`) with zero Gallery/Downloads files and zero Share notifications.
   - **Configurable via `live_sync.ini`** (hot-reloaded automatically without restart) or CLI flags (`--no-apollo-pause`, `--apollo-pause`, `--text-only`, `--images-only`):
     ```ini
     [LiveSync]
     Enabled=true
     SyncText=true
     SyncImages=true
     PauseDuringApolloSession=false
     ```
     Set `PauseDuringApolloSession=true` if you use **Apollo / Super-Artemis** streaming and want KDE Connect clipboard sync to auto-pause during active sessions (UDP `47998-48000` / TCP `48015`).
3. **`SnoreToast.cpp` (`SnoreToast-x64.exe`)**: Native dark-mode Win32 drop-in replacement for KDE's `SnoreToast.exe` (0 MB RAM at idle) for reliable Windows 10/11 **Accept / Reject** pairing popups.
4. **`kde_share.py`**: Minimal launcher that starts `dbus-daemon.exe` + `kdeconnectd.exe`.

## Build
```bat
rem C++ tools (MSVC x64)
rc.exe /nologo /fo KDEConnectSend.res KDEConnectSend.rc
cl.exe /nologo /O2 /EHsc /MT /W3 KDEConnectSend.cpp KDEConnectSend.res /Fe:KDEConnectSend.exe /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib shell32.lib dwmapi.lib advapi32.lib
cl.exe /nologo /O2 /EHsc /MT /W3 SnoreToast.cpp /Fe:SnoreToast.exe /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib shell32.lib dwmapi.lib

rem C# live clipboard watcher (.NET Framework 4.x x64)
C:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe /nologo /target:winexe /optimize+ /platform:x64 /r:System.Windows.Forms.dll /r:System.Drawing.dll /out:KDEClipboardLiveSync.exe KDEClipboardLiveSync.cs
```
