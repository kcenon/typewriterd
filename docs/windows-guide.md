# Windows 10/11 (`x64`) Installation & Usage Guide

Dedicated installation, package manager (`winget`), security boundary (RawInput / UIPI), Win32 System Tray, Preferences UI, source build, and packaging guide for **Windows 10/11 (`x64`)**.

Looking for macOS? See the [macOS 13+ Guide](macos-guide.md). For shared CLI flags and cross-platform comparison, see the [Installation Hub & CLI Reference](installation.md).

![Windows 10 and 11 x64 3-Step Onboarding Flow](images/setup-flow-windows.svg)

## 1. Install on Windows 10/11 (`x64`)

No Administrator privileges and no OS privacy settings toggles are required to install or run `typewriterd` on Windows. Standard releases bundle the 64 recorded IBM Model M WAV samples (`buckling`), all **15 zero-dependency MIT built-in DSP synthesizers**, `typewriterd.exe`, and `typewriterctl.exe`.

### Option A: Setup Installer (`setup.exe`, Recommended)

Download `TypewriterDaemon-0.5.0-windows-x64-setup.exe` from [GitHub Releases](https://github.com/kcenon/typewriterd/releases) (or use the locally packaged `dist\TypewriterDaemon-0.5.0-windows-x64-setup.exe`) and verify SHA-256 integrity if desired:

```powershell
Get-FileHash .\TypewriterDaemon-0.5.0-windows-x64-setup.exe -Algorithm SHA256
```

Run interactively (double-click) or silently from PowerShell:

```powershell
# Interactive GUI wizard
.\TypewriterDaemon-0.5.0-windows-x64-setup.exe

# Silent per-user install (no GUI prompts)
.\TypewriterDaemon-0.5.0-windows-x64-setup.exe --silent
```

What the per-user installer configures (under `%LOCALAPPDATA%` and `HKCU`, zero UAC prompts):
- Verifies embedded payload SHA-256 via Windows CNG (`BCrypt`) and extracts `typewriterd.exe`, `typewriterctl.exe`, `uninstall.exe`, `LICENSE`, `README.md`, and bundled `packs\buckling\` to `%LOCALAPPDATA%\Programs\TypewriterDaemon`.
- Creates Start Menu shortcuts (`TypewriterDaemon` and `Uninstall TypewriterDaemon`).
- Appends `%LOCALAPPDATA%\Programs\TypewriterDaemon` to your User `PATH` so `typewriterctl` works from any new terminal.
- Registers Launch at Login (`HKCU\Software\Microsoft\Windows\CurrentVersion\Run`) and Windows **Settings > Apps > Installed apps** (`HKCU\Software\Microsoft\Windows\CurrentVersion\Uninstall\TypewriterDaemon`).
- Starts `typewriterd.exe` immediately in the system tray.

Supported installer CLI switches:

| Switch | Alias | Effect |
| --- | --- | --- |
| `--silent` | `/S`, `/s`, `/quiet` | Unattended installation/uninstallation with no dialogs |
| `--install-dir <path>` | - | Override destination directory (default `%LOCALAPPDATA%\Programs\TypewriterDaemon`) |
| `--no-autostart` | - | Do not register `HKCU\...\Run` Launch at Login |
| `--no-launch` | - | Do not start `typewriterd.exe` after installing |
| `--no-path` | - | Do not modify User `PATH` |
| `--no-shortcuts` | - | Do not create Start Menu shortcuts |
| `--no-registry` | - | Do not write Add/Remove Programs uninstall registration |
| `--uninstall` | `/uninstall` | Stop running daemon and remove installation (preserves `%APPDATA%\typewriterd`) |

> **Windows SmartScreen Note**: Unsigned open-source `.exe` releases may trigger a Microsoft Defender SmartScreen prompt on first launch. Verify the SHA-256 hash against `SHA256SUMS.txt`, then click **More info -> Run anyway**.

### Option B: Windows Package Manager (`winget`)

Windows 10/11 ships with `winget` built in (the official Windows package manager counterpart to Homebrew on macOS). The repository includes a `winget validate`-verified singleton manifest at [`packaging/winget/kcenon.TypewriterDaemon.yaml`](../packaging/winget/kcenon.TypewriterDaemon.yaml), which is also attached to every GitHub Release:

```powershell
# Public WinGet catalog install (once submitted and merged into microsoft/winget-pkgs)
winget install kcenon.TypewriterDaemon

# Direct install from a local/release manifest (requires a published GitHub Release asset URL)
winget settings --enable LocalManifestFiles
winget install --manifest .\packaging\winget\kcenon.TypewriterDaemon.yaml

# Validate the manifest locally
winget validate --manifest .\packaging\winget\kcenon.TypewriterDaemon.yaml
```

> **Homebrew Tap vs. WinGet Note**: Unlike macOS Homebrew, which supports decentralized third-party GitHub Taps (`kcenon/homebrew-tap`) directly, WinGet's default catalog pulls from Microsoft's central `microsoft/winget-pkgs` repository. After tagging a GitHub Release, submit `kcenon.TypewriterDaemon.yaml` to `microsoft/winget-pkgs` (e.g., via `wingetcreate submit`) to enable zero-config `winget install kcenon.TypewriterDaemon` on all Windows PCs.

To uninstall after a Setup EXE or WinGet installation, use **Settings > Apps > Installed apps**, run `%LOCALAPPDATA%\Programs\TypewriterDaemon\uninstall.exe`, or run `winget uninstall kcenon.TypewriterDaemon`. Your configuration and custom packs under `%APPDATA%\typewriterd` are preserved.

### Option C: Portable Archive (`.zip`)

Extract `TypewriterDaemon-0.5.0-windows-x64.zip` anywhere and launch `typewriterd.exe`. No registry entries, Start Menu shortcuts, or `PATH` changes are created.

## 2. Passive `RawInput`, Secure Desktop & UIPI Boundaries

On Windows, `typewriterd` captures physical keyboard scancodes passively via `RawInput` (`RIDEV_INPUTSINK` on a hidden `HWND_MESSAGE` window) with zero global `WH_KEYBOARD_LL` hooks, zero admin privileges, and zero OS privacy toggles:

```powershell
typewriterd.exe --check-permissions
# Expected:
# input_monitoring_raw_input=granted
# secure_event_input=inactive
```

Two Windows security boundaries apply by design:
- **Secure Desktop**: UAC elevation prompts and the Windows Lock Screen run on an isolated desktop (`secure_event_input=active`). `typewriterd` resets held-key state and resumes automatically when the normal desktop returns.
- **UIPI (Elevated Windows)**: Windows User Interface Privilege Isolation prevents standard-privilege processes from receiving `RawInput` while an elevated (Run as Administrator) window has focus. `typewriterd` detects this automatically via token Integrity Level inspection, displays `Paused (Elevated App / UIPI)` in the tray menu (`auto_mute_reason: "elevated_window"` in `typewriterctl status`), and resumes immediately when returning to non-elevated windows.
- **Password Managers**: Because Windows has no global OS flag for regular in-app password inputs, add password managers (e.g., `1Password.exe`, `Bitwarden.exe`, `KeePass.exe`) to `app_rules` as `"mute"` if desired.

## 3. Windows System Tray, Volume Flyout & 3-Tab Preferences

![Windows 10 and 11 System Tray, Volume Flyout, and CLI Control Guide](images/tray-windows.svg)

All tray and Preferences UI strings localize automatically into **English** or **Korean** based on the Windows UI language, and the tray keycap icon adapts automatically to Windows Light and Dark taskbar themes.

- **Left-click** the keycap tray icon: Opens the floating **Volume Slider Flyout** (drag or scroll mouse wheel for live master volume control synced to `config.json` and active WASAPI endpoint profile).
- **Right-click** the keycap tray icon: Opens the full localized context menu:

| Menu Item | Action |
| --- | --- |
| Status Header | Displays version (`0.5.0`) and live state (`Active`, `Paused`, `Paused (Secure Input)`, `Paused (Elevated App / UIPI)`, `Muted (Built-in Speaker)`, `Muted (Mic Active)`, `Muted (App Rule)`, or `Disabled`) |
| Session Stats Row | Optional 1-line memory-only summary (`Session: N keys \| W WPM (peak P)`) when `show_session_stats` is enabled |
| **Pause Sound** / **Resume Sound** | Manual toggle with default shortcut `Ctrl+Alt+Shift+M` (`"ctrl+opt+shift+m"`, avoiding the Windows 11 reserved `Ctrl+Alt+Win` Microsoft 365 shortcut) |
| **Sound Pack >** | Categorized menu (`Favorites`, `Buckling & Clicky`, `Typewriter`, `Tactile`, `Linear`, `Topre`, `Custom Packs`) covering `buckling` + 15 MIT DSP synths |
| **Smart Auto-Mute >** | Toggles **Mute on Built-in Speaker** (`PKEY_AudioEndpoint_FormFactor` + `IKsJackDescription`), **Mute When Mic Active** (WASAPI capture sessions), **Global Mute Hotkey**, **Low-Cut (~140 Hz)**, **Auto-Boost During Music** (peak-verified `IAudioMeterInformation`), and 1-click **Mute Active App** / **Use Current Pack for Active App** rules (supports `.exe` and UWP `ApplicationFrameHost.exe` unwrapping; external keyboards are never auto-muted) |
| **Test Sound >** | Triggers synthetic **Typing Rhythm Preview** (6-stroke cadence), **Normal Key**, **Spacebar**, or **Return** |
| **Preferences...** | Opens the DPI-aware 3-tab Common Controls v6 Preferences window (**Audio & Device**, **Smart Rules & Hotkeys** with Running Apps `.exe`/UWP picker, ListView App Rules editor & thread-local Hotkey Recorder, **Session & Updates**) plus **Open Packs Folder** & **Import Pack...** (`IFileOpenDialog` + Media Foundation decoder) |
| **Launch at Login** | Toggles user login auto-start via `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` |
| **Reload Configuration** | Re-reads `%APPDATA%\typewriterd\config.json` (manual edits also hot-reload in ~250 ms via overlapped `ReadDirectoryChangesW`) |
| **Check for Updates...** | Explicitly queries the latest GitHub Release tag via WinHTTP on click only |
| **Quit TypewriterDaemon** | Stops the background daemon cleanly |

## 4. Windows Paths & Diagnostics

- **Config file**: `%APPDATA%\typewriterd\config.json` (default `toggle_hotkey`: `"ctrl+opt+shift+m"`)
- **Custom sound packs**: `%APPDATA%\typewriterd\packs\<pack>\pack.json`
- **Bundled release packs**: `%LOCALAPPDATA%\Programs\TypewriterDaemon\packs\<pack>\pack.json`
- **Control IPC endpoint & lock**: Owner-SID DACL Named Pipe (`PIPE_REJECT_REMOTE_CLIENTS`) derived from `%LOCALAPPDATA%\typewriterd\run\control.sock` + `Local\TypewriterDaemon_*` Named Mutex

```powershell
# Check RawInput and Secure Desktop status
typewriterd.exe --check-permissions

# Test WASAPI Shared Mode low-latency playback and auto-idle suspend
typewriterd.exe --self-test-audio

# Run in foreground with category/action trace (never logs characters)
typewriterd.exe --foreground --debug-events

# Example Windows per-app rules (case-insensitive) and Model M pack download
typewriterctl.exe set app_rule Zoom.exe=mute
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\install-buckling-pack.ps1
```

See [installation.md](installation.md#2-typewriterctl-cli--daemon-flags-reference) for the full `typewriterctl` command reference and [sound-packs.md](sound-packs.md) for all `config.json` options.

## 5. Building from Source, Agent Scripts & Packaging

Requires Visual Studio 2022 or newer (MSVC C++20 + Windows 10/11 SDK) and CMake 3.25+. [`CMakePresets.json`](../CMakePresets.json) auto-detects the installed Visual Studio version (VS 2022 or VS 2026).

```powershell
# Debug build and unit tests
cmake --preset windows-debug
cmake --build --preset windows-debug
ctest --preset windows-debug --output-on-failure

# Release build and unit tests
cmake --preset windows-release
cmake --build --preset windows-release
ctest --preset windows-release --output-on-failure

# AddressSanitizer build and tests
cmake --preset windows-asan
cmake --build --preset windows-asan
ctest --preset windows-asan --output-on-failure
```

> **ASan Runtime Note**: When running `ctest --preset windows-asan` outside a Visual Studio Developer PowerShell, ensure the MSVC host binary directory containing `clang_rt.asan_dynamic-x86_64.dll` is on `$env:PATH`.

### Per-User Developer Install & Uninstall Scripts

```powershell
# Build Release, install to %LOCALAPPDATA%\Programs\TypewriterDaemon, add User PATH, enable Run autostart, and launch
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\install-agent.ps1

# Optional flags on scripts/install-agent.ps1: -InstallDir <path>, -DspOnly, -NoStart, -NoAutoStart

# Stop daemon and remove binaries & autostart entry (preserves %APPDATA%\typewriterd)
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\uninstall-agent.ps1
```

### Distributable Setup EXE, Portable ZIP & WinGet Packaging

```powershell
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\package-windows.ps1
```

Produces under `dist/`:
- `TypewriterDaemon-<version>-windows-x64-setup.exe` (self-contained SHA-256-verified GUI/Silent installer)
- `TypewriterDaemon-<version>-windows-x64.zip` (portable archive)
- `kcenon.TypewriterDaemon.yaml` (WinGet manifest synced with installer SHA-256; also updated under `packaging/winget/`)
- `SHA256SUMS-windows.txt`

Optional flags and Authenticode signing environment variables in [`scripts/package-windows.ps1`](../scripts/package-windows.ps1):
- `-DspOnly`: omit GPL-2.0 Model M WAV samples for a pure-MIT distribution.
- `-Output <dir>`, `-SkipBuild`, `-SkipTests`: control output folder and incremental packaging.
- `SIGN_PFX`, `SIGN_PFX_PASSWORD`, `SIGN_TIMESTAMP_URL`: sign `typewriterd.exe` and `typewriterctl.exe` via `signtool.exe`.
