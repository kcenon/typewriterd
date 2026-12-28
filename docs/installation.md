# Installation Hub & CLI Reference

`typewriterd` ships native builds for **macOS 13.0+ (Universal `arm64` + `x86_64`)** and **Windows 10/11 (`x64`)**. Choose your platform guide for step-by-step installation, permissions, desktop UI, and build instructions:

- **[macOS 13+ Installation & Usage Guide (`docs/macos-guide.md`)](macos-guide.md)** -- Homebrew Cask, `.dmg`/`.pkg`/`.zip`, Gatekeeper quarantine, Input Monitoring TCC, AppKit Menu Bar, `launchd`, and local code signing.
- **[Windows 10/11 (`x64`) Installation & Usage Guide (`docs/windows-guide.md`)](windows-guide.md)** -- Setup EXE (`--silent`), WinGet (`winget`), portable `.zip`, zero-admin `RawInput` & UIPI, Win32 System Tray + Volume Flyout, `install-agent.ps1`, and MSVC packaging.

![Cross-Platform Quick Setup Flow](images/setup-flow.svg)

## 1. Prebuilt Release Assets (`v0.5.0`)

All release archives on [GitHub Releases](https://github.com/kcenon/typewriterd/releases) bundle the 64 recorded IBM Model M WAV samples (`buckling`) plus all **15 zero-dependency MIT built-in DSP synthesizers**.

| Artifact | Platform | Contents | Notes |
| --- | --- | --- | --- |
| `TypewriterDaemon-0.5.0-macos-universal.dmg` | macOS | `TypewriterDaemon.app` + `/Applications` drag link | Recommended macOS GUI installer (or use `brew install --cask kcenon/tap/typewriterdaemon`) |
| `TypewriterDaemon-0.5.0-macos-universal.pkg` | macOS | `TypewriterDaemon.app` + `/usr/local/bin/typewriterctl` symlink | Automated install via `Installer.app` or `installer` CLI |
| `TypewriterDaemon-0.5.0-macos-universal.zip` | macOS | Portable `TypewriterDaemon.app` archive | Scripted deployment |
| `TypewriterDaemon-0.5.0-windows-x64-setup.exe` | Windows | Per-user installer (`--silent` / `--uninstall` supported) | Recommended Windows installer (`%LOCALAPPDATA%\Programs\TypewriterDaemon`, Start Menu, User `PATH`, Launch at Login, `uninstall.exe`) |
| `TypewriterDaemon-0.5.0-windows-x64.zip` | Windows | Portable `typewriterd.exe`, `typewriterctl.exe`, and bundled `buckling` pack | Extract anywhere with zero registry changes |
| `kcenon.TypewriterDaemon.yaml` | Windows | WinGet singleton manifest | Matches `TypewriterDaemon-0.5.0-windows-x64-setup.exe` SHA-256 |
| `SHA256SUMS.txt` | All | Checksums for macOS and Windows assets | Verify with `shasum -a 256 -c` (macOS) or `Get-FileHash` (Windows) |

### Platform Quick Comparison

| Aspect | macOS 13+ ([macos-guide.md](macos-guide.md)) | Windows 10/11 x64 ([windows-guide.md](windows-guide.md)) |
| --- | --- | --- |
| Package Manager | `brew install --cask kcenon/tap/typewriterdaemon` | `winget install kcenon.TypewriterDaemon` (or local `--manifest`) |
| OS Permissions | Input Monitoring TCC toggle (2s zero-restart auto-attach) | None required (passive `RawInput` without admin rights) |
| Security Auto-Pause | Secure Event Input (password fields, `sudo`, Touch ID) | Secure Desktop (UAC, Lock Screen) & UIPI elevated Admin windows |
| Desktop UI | AppKit Menu Bar (`NSStatusItem` inline slider) & 3-tab Prefs (`Cmd+,`) | Win32 System Tray (left-click Volume Flyout, right-click menu) & 3-tab Prefs |
| Login Auto-Start | `SMAppService` (or `launchd` via `scripts/install-agent.sh`) | `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` |
| Default Toggle Hotkey | `Ctrl+Opt+Cmd+M` (`"ctrl+opt+cmd+m"`) | `Ctrl+Alt+Shift+M` (`"ctrl+opt+shift+m"`) |
| Config & Packs Path | `~/.config/typewriterd/` | `%APPDATA%\typewriterd\` |
| Control IPC Transport | POSIX `AF_UNIX` socket + `flock` | Per-user owner-DACL Named Pipe + Named Mutex |

## 2. `typewriterctl` CLI & Daemon Flags Reference

![macOS Menu Bar, Windows System Tray, and CLI Control Guide](images/menubar-guide.svg)

Both macOS (`typewriterctl`) and Windows (`typewriterctl.exe`) share the identical JSON control protocol and command grammar:

```bash
typewriterctl status               # Human-readable daemon, context, audio, permission, and stats report
typewriterctl --json status        # Machine-readable JSON output
typewriterctl stats [--reset]      # Print or reset memory-only session keystroke/WPM statistics
typewriterctl pause | resume | toggle
typewriterctl volume 80            # Master volume 0..100
typewriterctl pack holy-panda      # Switch built-in or custom pack
typewriterctl packs                # List all available built-in and custom packs
typewriterctl set low_cut_enabled on
typewriterctl set pitch_semitones -1.5
typewriterctl set tone_tilt 0.35
typewriterctl set favorite_packs buckling,eg-oreo,topre-pbt
typewriterctl set media_boost_enabled on
typewriterctl set media_boost_db 12
typewriterctl set remember_device_profiles on
typewriterctl set toggle_hotkey ctrl+opt+cmd+m      # Windows default: ctrl+opt+shift+m (alt/win aliases supported)
typewriterctl set next_pack_hotkey ctrl+opt+cmd+p
typewriterctl set show_session_stats on
typewriterctl set mute_on_builtin_speaker on
typewriterctl set mute_on_mic_active on
typewriterctl set room_resonance 0.20
typewriterctl set app_rule us.zoom.xos=mute         # Windows example: Zoom.exe=mute
typewriterctl import-pack ~/Downloads/mechvibes-pack --name my-nk-cream
typewriterctl reload               # Reload config.json and active sound pack
typewriterctl test preview         # Trigger 6-keystroke typing rhythm preview
typewriterctl test [category]      # Trigger synthetic keystroke (normal, space, return, bell, ...)
typewriterctl shutdown             # Cleanly terminate running daemon
```

Add `--json` for raw JSON output or `--socket <path>` to target a custom IPC endpoint.

### Daemon Flags (`typewriterd` / `typewriterd.exe`)

```bash
typewriterd --check-permissions    # Print input backend and Secure Input/Desktop state and exit
typewriterd --self-test-audio      # Play audible stereo burst test via CoreAudio/WASAPI and exit
typewriterd --debug-events         # Print category/action/source/pan events (no characters) in foreground
typewriterd --foreground           # Attach console/terminal logging
typewriterd --config <path>        # Custom config.json path
typewriterd --socket <path>        # Custom IPC endpoint (AF_UNIX path on macOS; Named Pipe seed on Windows)
typewriterd --no-input             # Disable hardware input listeners (synthetic/IPC testing)
typewriterd --no-menubar           # Disable macOS NSStatusItem or Windows system tray icon
typewriterd --version              # Print version and exit
```

## Related Documentation

- [macOS 13+ Guide](macos-guide.md) -- Complete macOS installation, TCC, Menu Bar, `launchd`, and universal packaging guide
- [Windows 10/11 (`x64`) Guide](windows-guide.md) -- Complete Windows installation, WinGet, UIPI, System Tray, and MSVC packaging guide
- [Architecture & Threading Model](architecture.md) -- Shared `DaemonRuntime`, lock-free audio pipeline, and platform backends
- [Sound Packs & Configuration Reference](sound-packs.md) -- All 16 sound packs, `import-pack`, `pack.json`, and `config.json` schema
