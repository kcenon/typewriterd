# Sound Packs & Configuration Reference

`typewriterd` supports recorded acoustic packs (defaulting to authentic IBM Model M buckling spring samples), fifteen zero-dependency MIT built-in physical synthesis presets (with clean-room per-mode decay modal synthesis and zero bundled third-party audio samples), automatic peak loudness normalization, Mechvibes/Bucklespring pack importing, and user-created custom packs.

![Measured Acoustic Waveforms](images/waveforms.svg)

## 1. Built-In & Standard Sound Packs

| Pack Name | Source | License | Description |
| --- | --- | --- | --- |
| `buckling` (default) | Recorded IBM Model M WAVs (`zevv/bucklespring`, installed to `~/.config/typewriterd/packs/buckling` on macOS or `%APPDATA%\typewriterd\packs\buckling` on Windows, or bundled inside release packages) | GPL-2.0 | Real mechanical Model M buckling-spring recordings per key group; falls back transparently to `buckling-dsp` if sample files are absent |
| `buckling-dsp` | Built-in modal synthesizer (`src/audio/typewriter_synth.cpp`) | MIT | Synthesized double-snap buckling click, steel backplate resonance, and damped release transients |
| `typewriter` | Built-in vintage typewriter synthesizer | MIT | Crisp lever-hammer attack, platen thump, and metallic margin bell |
| `selectric` | Built-in IBM Selectric synthesizer | MIT | Electromechanical typeball latch, motorized platen strike, and electric carrier return zip |
| `topre` | Built-in electro-capacitive synthesizer | MIT | Warm silicone-dome thock and muted plate bottoming |
| `topre-pbt` | Built-in clean-room modal DSP synthesizer | MIT | Hybrid silenced Topre dome thock paired with characteristic warm PBT upstroke return |
| `holy-panda` | Built-in long-pole tactile synthesizer | MIT | Rounded pre-actuation tactile leaf bump and deep marbly POM/nylon bottom-out |
| `eg-oreo` | Built-in clean-room modal DSP synthesizer | MIT | Brief popping tactile snap backed by deep sub-300 Hz bottom-out resonance |
| `eg-crystal-purple` | Built-in clean-room modal DSP synthesizer | MIT | Bright crystal polycarbonate tactile pre-bump and fast-decaying snappy clack |
| `cherry-brown` | Built-in light tactile synthesizer | MIT | Subtle light tactile tick with crisp ABS housing rebound |
| `linear` | Built-in lubricated linear synthesizer | MIT | Smooth creamy POM/PBT bottom-out and quiet top-out bounce |
| `mx-red` | Built-in clean-room modal DSP synthesizer | MIT | Crisp light linear stroke with bright thin ABS stem and housing mid-ring |
| `mx-black-pbt` | Built-in clean-room modal DSP synthesizer | MIT | Heavy-spring linear impact with thick PBT upper-mid resonance and tight rebound |
| `mx-blue` | Built-in click-jacket synthesizer | MIT | Crisp two-stage click leaf snap and tactile reset click |
| `alps-white` | Built-in Alps SKCM clicky synthesizer | MIT | Bold vintage click-leaf snap and heavy steel-chassis clack |
| `silent-tactile` | Built-in damped tactile synthesizer | MIT | Silicone-dampened low-harshness office thump with rolled-off highs |

### Pack Resolution & Peak Normalization

When `pack_name` is loaded (at startup, on `app_rules` match, or via `typewriterctl pack <name>`):

1. Look in `<packs_dir>/<pack_name>/pack.json` (default: `~/.config/typewriterd/packs/<pack_name>/pack.json` on macOS, `%APPDATA%\typewriterd\packs\<pack_name>\pack.json` on Windows).
2. If not found, check the bundled packs directory (`Contents/Resources/packs/<pack_name>/pack.json` on macOS, or `<install_dir>\packs\<pack_name>\pack.json` on Windows).
3. If `pack_name` matches any built-in synthesizer in `typewriter::builtin_dsp_packs()` (15 MIT presets listed above), instantiate it directly without reading any external audio files.
4. If `pack_name` is `"buckling"` and no external WAV directory is found, fall back seamlessly to `"buckling-dsp"`.
5. When `normalize_packs` is enabled (`true` by default), external pack samples (excluding `margin_bell`) are uniformly normalized using the median key-down peak toward `0.85f` (gain clamped to `0.25x..4.0x`) so isolated loud key-up outliers never attenuate normal typing levels.

Install or update the Model M pack manually using:

```bash
# macOS
./scripts/install-buckling-pack.sh ~/.config/typewriterd/packs/buckling

# Windows (PowerShell)
pwsh -NoProfile -ExecutionPolicy Bypass -File .\scripts\install-buckling-pack.ps1
```

## 2. Importing Community Packs (`typewriterctl import-pack` & Preferences UI)

`typewriterctl import-pack` (or the **Import Pack...** button in the Preferences window) converts **Mechvibes v1** (`config.json` single-sprite `defines` or multi-file key maps), **Mechvibes v2** (`config_version: "2"`, `audio_file` + `definitions[].timing` down/up slices), and **Bucklespring-style** WAV folders (`XX-1.wav` / `XX-0.wav`) into your packs directory with a ready-to-use `pack.json`. Native platform decoders (`ExtAudioFile` on macOS for `.caf`/`.aiff`/`.m4a`/`.mp3`, Windows Media Foundation on Windows for `.mp3`/`.m4a`/`.aac`/`.flac`/`.wma`) decode automatically; `.ogg` sprites fall back to `ffmpeg` if installed on `PATH`.

```bash
typewriterctl import-pack ~/Downloads/nk-cream-mechvibes --name nk-cream
typewriterctl pack nk-cream
```

## 3. Creating Custom Sound Packs (`pack.json`)

Place a directory such as `~/.config/typewriterd/packs/my-pack/` (macOS) or `%APPDATA%\typewriterd\packs\my-pack\` (Windows) containing a `pack.json` manifest and audio files (`.wav` decoded natively via C++ RIFF parser; `.caf`/`.aiff`/`.m4a`/`.mp3` via macOS `ExtAudioFile`; `.mp3`/`.m4a`/`.aac`/`.flac`/`.wma` via Windows Media Foundation; `.ogg` via optional `ffmpeg`):

```json
{
  "name": "my-custom-pack",
  "normal": ["key-1.wav", "key-2.wav", "key-3.wav", "key-4.wav"],
  "space": ["space-1.wav", "space-2.wav"],
  "return": ["enter-1.wav"],
  "backspace": ["back-1.wav"],
  "modifier": ["mod-1.wav"],
  "modifier_shift": ["shift-1.wav"],
  "key_up": ["up-1.wav", "up-2.wav"],
  "margin_bell": ["bell.wav"]
}
```

### Supported `pack.json` Keys

All paths must be safe relative paths inside the pack directory (no `..` traversal or absolute paths). Multiple filenames per key array enable automatic round-robin anti-machine-gun variation. Any omitted slot inherits the built-in `buckling-dsp` sound so partial packs remain complete.

| Key | Applies To | Shorthand Group |
| --- | --- | --- |
| `name` | Display pack identifier | - |
| `normal` | Alphanumeric, digits, punctuation keys | - |
| `space` | Spacebar | - |
| `return` | Return and Numpad Enter | - |
| `backspace` | Backspace / Delete | - |
| `forward_delete` | Forward Delete (`Fn+Backspace` on macOS, `Delete` key on Windows) | - |
| `tab` | Tab key | - |
| `escape` | Escape key | `aux` |
| `arrow` | Left / Right / Up / Down arrows | `aux` |
| `navigation` | Home / End / Page Up / Page Down / Help (plus `Insert` / Context Menu `Apps` on Windows) | `aux` |
| `function_key` | F1 - F20 (macOS), F1 - F24 (Windows) | `aux` |
| `modifier_shift` | Left / Right Shift | `modifier` |
| `modifier_control` | Left / Right Control | `modifier` |
| `modifier_option` | Left / Right Option (macOS) / Alt (Windows) | `modifier` |
| `modifier_command` | Left / Right Command (macOS) / Win (Windows) | `modifier` |
| `caps_lock` | Caps Lock (including quick macOS IME switch taps) | `modifier` |
| `fn_globe` | Fn / Globe key (macOS) | `modifier` |
| `media_volume` | Volume Up / Down / Mute | `aux` |
| `media_brightness` | Display Brightness Up / Down | `aux` |
| `media_playback` | Play / Pause / Next / Previous / Stop Track | `aux` |
| `system_aux` | Other auxiliary keys (including Windows Korean `Hangul`/`Hanja`, `PrintScreen`, `ScrollLock`, `NumLock`, `Pause`) | `aux` |
| `key_up` | Release transient for typing keys | - |
| `modifier_up` | Release transient for modifier keys | - |
| `margin_bell` | Vintage typewriter return / column bell | - |

> Specific category keys (`modifier_shift`, `escape`, etc.) override `modifier` and `aux` shorthand groups regardless of key order inside `pack.json`.

## 4. Configuration Reference (`config.json`)

Default location: `~/.config/typewriterd/config.json` (macOS) or `%APPDATA%\typewriterd\config.json` (Windows). External edits reload automatically (~250 ms debounce), and values outside safe bounds are clamped on load (`src/core/config.cpp`).

```json
{
  "volume": 0.8,
  "pack_name": "buckling",
  "packs_dir": "~/.config/typewriterd/packs",
  "enabled": true,
  "key_up_enabled": true,
  "key_up_gain": 0.8,
  "auto_repeat_enabled": true,
  "auto_repeat_gain": 0.85,
  "max_repeat_hz": 35,
  "stereo_pan_strength": 0.5,
  "velocity_dynamics": 0.25,
  "room_resonance": 0.15,
  "pitch_semitones": 0.0,
  "tone_tilt": 0.0,
  "low_cut_enabled": false,
  "media_boost_enabled": true,
  "media_boost_db": 12,
  "normalize_packs": true,
  "remember_device_profiles": true,
  "device_profiles": {},
  "favorite_packs": [],
  "mute_on_builtin_speaker": false,
  "mute_on_mic_active": false,
  "toggle_hotkey_enabled": true,
  "toggle_hotkey": "ctrl+opt+cmd+m",
  "next_pack_hotkey": "",
  "show_session_stats": true,
  "margin_bell_mode": "off",
  "margin_bell_column": 72,
  "idle_timeout_ms": 15000,
  "preferred_buffer_frames": 128,
  "app_rules": {
    "us.zoom.xos": "mute",
    "Zoom.exe": "mute",
    "com.apple.Notes": "typewriter"
  }
}
```

| Field | Default | Valid Range | Purpose |
| --- | --- | --- | --- |
| `volume` | `0.8` | `0.0 .. 1.0` | Master output gain (`typewriterctl volume <0-100>` scales this) |
| `pack_name` | `"buckling"` | Non-empty string | Active sound pack (`buckling`, any built-in DSP pack listed by `typewriterctl packs`, or custom dir) |
| `packs_dir` | `"~/.config/typewriterd/packs"` (macOS) / `"%APPDATA%\\typewriterd\\packs"` (Windows) | Directory path | Base directory scanned for custom pack subdirectories (UTF-8 paths supported on both platforms) |
| `enabled` | `true` | `true` / `false` | Master enable flag; disabling prevents playback until re-enabled |
| `key_up_enabled` | `true` | `true` / `false` | Enables key-release acoustic transients (`key_up` / `modifier_up`) |
| `key_up_gain` | `0.8` | `0.0 .. 1.5` | Gain multiplier applied to release sounds |
| `auto_repeat_enabled` | `true` | `true` / `false` | Plays keystrokes emitted by OS key hold-to-repeat |
| `auto_repeat_gain` | `0.85` | `0.0 .. 1.5` | Gain multiplier for repeated hold events |
| `max_repeat_hz` | `35` | `1.0 .. 100.0` | Maximum repeat trigger rate per held key |
| `stereo_pan_strength` | `0.5` | `0.0 .. 1.0` | Stereo field width (`0.0` = centered mono, `1.0` = wide left-right physical layout) |
| `velocity_dynamics` | `0.25` | `0.0 .. 1.0` | Keystroke cadence velocity/brightness scaling (`0.0` disables cadence dynamics) |
| `room_resonance` | `0.15` | `0.0 .. 1.0` | RT-safe stereo desk early reflection amount (`0.0` disables dry-only bypass) |
| `pitch_semitones` | `0.0` | `-6.0 .. +6.0` | Global pitch shift in semitones applied to keystrokes (`0.5` st steps in UI) |
| `tone_tilt` | `0.0` | `-1.0 .. +1.0` | Spectral warmth/brightness tilt around 1.4 kHz (`-1.0` warm thock, `+1.0` crisp snap) |
| `low_cut_enabled` | `false` | `true` / `false` | Enables ~140 Hz 1-pole high-pass filter to reduce low-end desk boom |
| `media_boost_enabled` | `true` | `true` / `false` | Automatically boosts gain and click presence (~2.8 kHz) while external media/music apps play |
| `media_boost_db` | `12.0` | `0.0 .. 24.0` | Boost amount in dB applied when external media playback is detected (respects `0%` mute) |
| `normalize_packs` | `true` | `true` / `false` | Median-peak normalizes external WAV/audio packs toward uniform key-down loudness |
| `remember_device_profiles` | `true` | `true` / `false` | Automatically saves and restores `pack_name`, `pitch_semitones`, `tone_tilt`, `volume`, `room_resonance`, and `low_cut_enabled` per output device UID (CoreAudio HAL UID on macOS, WASAPI endpoint ID on Windows) |
| `device_profiles` | `{}` | Map `device_uid` -> profile object | Stored per-device audio profile (`volume`, `room_resonance`, `low_cut_enabled`, `pack_name`, `pitch_semitones`, `tone_tilt`) |
| `favorite_packs` | `[]` | Array of pack names | Ordered list pinned to top of Sound Pack menu and prioritized by `next_pack_hotkey` when `>= 2` entries exist |
| `mute_on_builtin_speaker` | `false` | `true` / `false` | Automatically mutes when default output uses built-in laptop or all-in-one internal speakers |
| `mute_on_mic_active` | `false` | `true` / `false` | Automatically mutes when any microphone input stream is active (CoreAudio on macOS, WASAPI capture sessions on Windows) |
| `toggle_hotkey_enabled` | `true` | `true` / `false` | Enables global manual pause/resume shortcut |
| `toggle_hotkey` | `"ctrl+opt+cmd+m"` (macOS) / `"ctrl+opt+shift+m"` (Windows) | Hotkey string (`mod+...+key`) | Global pause/resume shortcut parsed by `HotkeySpec` (modifiers: `ctrl`, `opt`/`alt`, `shift`, `cmd`/`super`/`win`/`windows`) |
| `next_pack_hotkey` | `""` | Hotkey string or `""` | Optional global shortcut to cycle available sound packs (`""` disables) |
| `show_session_stats` | `true` | `true` / `false` | Shows memory-only keystroke count and rolling WPM summary in the macOS menu bar or Windows system tray menu |
| `margin_bell_mode` | `"off"` | `"off"`, `"on_return"`, `"at_column"` | Typewriter bell behavior: silent, on Return, or upon passing `margin_bell_column` |
| `margin_bell_column` | `72` | `1 .. 240` | Column threshold used when `margin_bell_mode` is `"at_column"` |
| `idle_timeout_ms` | `15000` | `0 .. 300000` | Silence window before suspending the audio stream (`AudioOutputUnitStop` on macOS, `IAudioClient::Stop` on Windows; `0` disables auto-idle stop) |
| `preferred_buffer_frames` | `128` | `32 .. 2048` | Preferred audio I/O buffer size in frames (CoreAudio HAL / WASAPI `IAudioClient3`) |
| `app_rules` | `{}` | Map `app_id` -> `"mute"` or pack name | Per-app overrides using exact match or longest `prefix*` wildcard (case-sensitive macOS bundle ID; case-insensitive Windows `.exe` filename / UWP package / AUMID) |
