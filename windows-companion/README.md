# Windows Share-Only Companion (`KDEConnectSend`)

Lightweight native Win32 C++ file-share sender for standalone `kdeconnectd.exe` + `kdeconnect-cli.exe`.

## What it fixes
- **Windows `.lnk` shortcuts**: Qt on Windows treats `.lnk` files as symlinks and fails or dereferences them when passed to `kdeconnect-cli --share`. `KDEConnectSend` copies raw `.lnk` bytes to a temporary `<name>.lnk.kdekeep` file (no zipping), sends it via `kdeconnect-cli.exe`, and deletes the temp copy. The patched Android APK strips `.kdekeep` on arrival so the exact `.lnk` file lands untouched.
- **Exact `.exe` / `.dll` / arbitrary extensions**: The patched Android receiver bypasses Android SAF / `MimeTypeMap` rewriting (which normally turns `.exe` and `.dll` into `.com`).

## Build (MSVC x64)
```bat
rc.exe /nologo /fo KDEConnectSend.res KDEConnectSend.rc
cl.exe /nologo /O2 /EHsc /MT /W3 KDEConnectSend.cpp KDEConnectSend.res /Fe:KDEConnectSend.exe /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib shell32.lib dwmapi.lib advapi32.lib
```
