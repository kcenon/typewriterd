# Sound Packs & Configuration Reference

`typewriterd` supports recorded acoustic packs (defaulting to authentic IBM Model M buckling spring samples), zero-dependency built-in physical synthesis presets, and user-created custom packs.

![Measured Acoustic Waveforms](images/waveforms.png)

## 1. Built-In & Standard Sound Packs

| Pack Name | Source | License | Description |
| --- | --- | --- | --- |
| `buckling` (default) | Recorded IBM Model M WAVs (`zevv/bucklespring`, installed to `~/.config/typewriterd/packs/buckling` or bundled inside release apps) | GPL-2.0 | Real mechanical Model M buckling-spring recordings per key group; falls back transparently to `buckling-dsp` if sample files are absent |
| `buckling-dsp` | Built-in modal synthesizer (`src/audio/typewriter_synth.cpp`) | MIT | Synthesized double-snap buckling click, steel backplate resonance, and damped release transients |
| `typewriter` | Built-in vintage typewriter synthesizer | MIT | Crisp lever-hammer attack, platen thump, and metallic margin bell |

### Pack Resolution Order

When `pack_name` is loaded (at startup or via `typewriterctl pack <name>`):

1. Look in `<packs_dir>/<pack_name>/pack.json` (default: `~/.config/typewriterd/packs/<pack_name>/pack.json`).
2. If not found, check the app bundle's `Contents/Resources/packs/<pack_name>/pack.json`.
3. If `pack_name` is `"buckling-dsp"` or `"typewriter"`, instantiate the built-in DSP synthesizer directly.
4. If `pack_name` is `"buckling"` and no external WAV directory is found, fall back seamlessly to `"buckling-dsp"`.

Install or update the Model M pack manually using:

```bash
./scripts/install-buckling-pack.sh ~/.config/typewriterd/packs/buckling
```

## 2. Creating Custom Sound Packs (`pack.json`)

Place a directory such as `~/.config/typewriterd/packs/my-pack/` containing a `pack.json` manifest and audio files (`.wav` decoded natively via C++ RIFF parser; `.caf`, `.aiff`, and `.m4a` decoded via macOS `ExtAudioFile`):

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
| `forward_delete` | Forward Delete (`Fn+Backspace`) | - |
| `tab` | Tab key | - |
| `escape` | Escape key | `aux` |
| `arrow` | Left / Right / Up / Down arrows | `aux` |
| `navigation` | Home / End / Page Up / Page Down / Help | `aux` |
| `function_key` | F1 - F20 | `aux` |
| `modifier_shift` | Left / Right Shift | `modifier` |
| `modifier_control` | Left / Right Control | `modifier` |
| `modifier_option` | Left / Right Option | `modifier` |
| `modifier_command` | Left / Right Command | `modifier` |
| `caps_lock` | Caps Lock (including quick IME switch taps) | `modifier` |
| `fn_globe` | Fn / Globe key | `modifier` |
| `media_volume` | Volume Up / Down / Mute | `aux` |
| `media_brightness` | Display Brightness Up / Down | `aux` |
| `media_playback` | Play / Pause / Next / Previous Track | `aux` |
| `system_aux` | Other auxiliary HID keys | `aux` |
| `key_up` | Release transient for typing keys | - |
| `modifier_up` | Release transient for modifier keys | - |
| `margin_bell` | Vintage typewriter return / column bell | - |

> Specific category keys (`modifier_shift`, `escape`, etc.) override `modifier` and `aux` shorthand groups regardless of key order inside `pack.json`.

## 3. Configuration Reference (`config.json`)

Default location: `~/.config/typewriterd/config.json`. Values outside safe bounds are automatically clamped on load (`src/core/config.cpp`).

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
  "margin_bell_mode": "off",
  "margin_bell_column": 72,
  "idle_timeout_ms": 15000,
  "preferred_buffer_frames": 128
}
```

| Field | Default | Valid Range | Purpose |
| --- | --- | --- | --- |
| `volume` | `0.8` | `0.0 .. 1.0` | Master output gain (`typewriterctl volume <0-100>` scales this) |
| `pack_name` | `"buckling"` | Non-empty string | Active sound pack name (`buckling`, `buckling-dsp`, `typewriter`, or custom dir) |
| `packs_dir` | `"~/.config/typewriterd/packs"` | Directory path | Base directory scanned for custom pack subdirectories |
| `enabled` | `true` | `true` / `false` | Master enable flag; disabling prevents playback until re-enabled |
| `key_up_enabled` | `true` | `true` / `false` | Enables key-release acoustic transients (`key_up` / `modifier_up`) |
| `key_up_gain` | `0.8` | `0.0 .. 1.5` | Gain multiplier applied to release sounds |
| `auto_repeat_enabled` | `true` | `true` / `false` | Plays keystrokes emitted by macOS OS hold-to-repeat |
| `auto_repeat_gain` | `0.85` | `0.0 .. 1.5` | Gain multiplier for repeated hold events |
| `max_repeat_hz` | `35` | `1.0 .. 100.0` | Maximum repeat trigger rate per held key |
| `stereo_pan_strength` | `0.5` | `0.0 .. 1.0` | Stereo field width (`0.0` = centered mono, `1.0` = wide left-right physical layout) |
| `margin_bell_mode` | `"off"` | `"off"`, `"on_return"`, `"at_column"` | Typewriter bell behavior: silent, on Return, or upon passing `margin_bell_column` |
| `margin_bell_column` | `72` | `1 .. 240` | Column threshold used when `margin_bell_mode` is `"at_column"` |
| `idle_timeout_ms` | `15000` | `0 .. 300000` | Silence window before `AudioOutputUnitStop()` (0 disables auto-idle stop) |
| `preferred_buffer_frames` | `128` | `32 .. 2048` | Preferred CoreAudio I/O buffer size in frames |
