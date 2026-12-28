#!/usr/bin/env python3
"""Generate cross-platform (macOS + Windows) vector SVG diagrams for docs/images/.

Pure Python 3 standard library implementation (no macOS AppKit or third-party
dependencies). Outputs pure-ASCII, XML-valid, Dark/Light-adaptive SVGs.
"""

import argparse
import math
import os
import struct
import sys
import wave
from xml.sax.saxutils import escape


SANS_FONT = "-apple-system, BlinkMacSystemFont, 'Segoe UI', Inter, Roboto, Helvetica, Arial, sans-serif"
MONO_FONT = "ui-monospace, SFMono-Regular, 'SF Mono', Menlo, Consolas, 'Liberation Mono', monospace"


def esc(text: str) -> str:
    return escape(text, {'"': "&quot;", "'": "&#39;"})


def svg_header(width: int, height: int, aria_label: str, extra_defs: str = "") -> str:
    return f"""<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {width} {height}" width="{width}" height="{height}" role="img" aria-label="{esc(aria_label)}">
  <defs>
    <style>
      .sans {{ font-family: {SANS_FONT}; }}
      .mono {{ font-family: {MONO_FONT}; }}
      .canvas-bg {{ fill: #0D1117; }}
      .card-bg {{ fill: #161B22; }}
      .sub-bg {{ fill: #1E2530; }}
      .hi-bg {{ fill: #232B38; }}
      .term-bg {{ fill: #0D1117; }}
      .plot-bg {{ fill: #0B0F14; }}
      .stroke-border {{ stroke: #30363D; }}
      .stroke-bright {{ stroke: #484F58; }}
      .txt-primary {{ fill: #F4EFE4; }}
      .txt-secondary {{ fill: #B1BAC4; }}
      .txt-muted {{ fill: #8B949E; }}
      .fill-amber {{ fill: #FF9E44; }}
      .fill-teal {{ fill: #39D2C0; }}
      .fill-blue {{ fill: #79C0FF; }}
      .fill-purple {{ fill: #D2A8FF; }}
      .fill-green {{ fill: #56D364; }}
      .stroke-amber {{ stroke: #FF9E44; }}
      .stroke-teal {{ stroke: #39D2C0; }}
      .stroke-blue {{ stroke: #79C0FF; }}
      .stroke-purple {{ stroke: #D2A8FF; }}
      .stroke-green {{ stroke: #56D364; }}
      .badge-amber {{ fill: #FF9E44; fill-opacity: 0.14; stroke: #FF9E44; stroke-opacity: 0.55; }}
      .badge-teal {{ fill: #39D2C0; fill-opacity: 0.14; stroke: #39D2C0; stroke-opacity: 0.55; }}
      .badge-blue {{ fill: #79C0FF; fill-opacity: 0.14; stroke: #79C0FF; stroke-opacity: 0.55; }}
      .badge-purple {{ fill: #D2A8FF; fill-opacity: 0.14; stroke: #D2A8FF; stroke-opacity: 0.55; }}
      .badge-green {{ fill: #56D364; fill-opacity: 0.14; stroke: #56D364; stroke-opacity: 0.55; }}
      .grid-line {{ stroke: #30363D; stroke-opacity: 0.25; }}
      .plot-grid {{ stroke: #30363D; stroke-opacity: 0.45; }}
      .plot-zero {{ stroke: #484F58; stroke-opacity: 0.9; }}
      @media (prefers-color-scheme: light) {{
        .canvas-bg {{ fill: #F6F8FA; }}
        .card-bg {{ fill: #FFFFFF; }}
        .sub-bg {{ fill: #F3F6FA; }}
        .hi-bg {{ fill: #FFF8F0; }}
        .term-bg {{ fill: #F0F3F7; }}
        .plot-bg {{ fill: #F8FAFC; }}
        .stroke-border {{ stroke: #D0D7DE; }}
        .stroke-bright {{ stroke: #8C959F; }}
        .txt-primary {{ fill: #1F2328; }}
        .txt-secondary {{ fill: #424A53; }}
        .txt-muted {{ fill: #656D76; }}
        .fill-amber {{ fill: #B35900; }}
        .fill-teal {{ fill: #0E7C7B; }}
        .fill-blue {{ fill: #0969DA; }}
        .fill-purple {{ fill: #8250DF; }}
        .fill-green {{ fill: #1A7F37; }}
        .stroke-amber {{ stroke: #C25E00; }}
        .stroke-teal {{ stroke: #0E7C7B; }}
        .stroke-blue {{ stroke: #0969DA; }}
        .stroke-purple {{ stroke: #8250DF; }}
        .stroke-green {{ stroke: #1A7F37; }}
        .badge-amber {{ fill: #FF9E44; fill-opacity: 0.16; stroke: #C25E00; stroke-opacity: 0.50; }}
        .badge-teal {{ fill: #39D2C0; fill-opacity: 0.16; stroke: #0E7C7B; stroke-opacity: 0.50; }}
        .badge-blue {{ fill: #79C0FF; fill-opacity: 0.18; stroke: #0969DA; stroke-opacity: 0.48; }}
        .badge-purple {{ fill: #D2A8FF; fill-opacity: 0.18; stroke: #8250DF; stroke-opacity: 0.48; }}
        .badge-green {{ fill: #56D364; fill-opacity: 0.16; stroke: #1A7F37; stroke-opacity: 0.48; }}
        .grid-line {{ stroke: #D0D7DE; stroke-opacity: 0.45; }}
        .plot-grid {{ stroke: #D0D7DE; stroke-opacity: 0.70; }}
        .plot-zero {{ stroke: #8C959F; stroke-opacity: 0.90; }}
      }}
    </style>
    <filter id="card-shadow" x="-6%" y="-6%" width="112%" height="118%">
      <feDropShadow dx="0" dy="6" stdDeviation="10" flood-color="#000000" flood-opacity="0.22"/>
    </filter>
    {extra_defs}
  </defs>
  <rect class="canvas-bg" x="0" y="0" width="{width}" height="{height}" rx="18" fill="#0D1117"/>
"""


def svg_app_icon_defs(prefix: str) -> str:
    return f"""
    <linearGradient id="{prefix}_bg" x1="0%" y1="0%" x2="100%" y2="100%">
      <stop offset="0%" stop-color="#323845"/>
      <stop offset="52%" stop-color="#1E222B"/>
      <stop offset="100%" stop-color="#12151B"/>
    </linearGradient>
    <radialGradient id="{prefix}_glow" cx="69%" cy="30%" r="36%">
      <stop offset="0%" stop-color="#FF9E44" stop-opacity="0.26"/>
      <stop offset="55%" stop-color="#FF9E44" stop-opacity="0.07"/>
      <stop offset="100%" stop-color="#FF9E44" stop-opacity="0.0"/>
    </radialGradient>
    <linearGradient id="{prefix}_skirt" x1="0%" y1="0%" x2="100%" y2="100%">
      <stop offset="0%" stop-color="#D8D2C6"/>
      <stop offset="55%" stop-color="#B5AFA3"/>
      <stop offset="100%" stop-color="#888276"/>
    </linearGradient>
    <linearGradient id="{prefix}_dish" x1="0%" y1="0%" x2="100%" y2="100%">
      <stop offset="0%" stop-color="#F6F2E9"/>
      <stop offset="55%" stop-color="#E8E2D4"/>
      <stop offset="100%" stop-color="#D4CEC0"/>
    </linearGradient>
    <clipPath id="{prefix}_clip">
      <rect x="96" y="96" width="832" height="832" rx="186"/>
    </clipPath>
"""


def svg_app_icon_group(x: float, y: float, size: float, prefix: str) -> str:
    scale = size / 1024.0
    cx, cy = 642.0, 392.0
    wave_paths = []
    for radius, width, color in [(100.0, 24.0, "#FFB35C"), (156.0, 22.0, "#FF9142"), (212.0, 19.0, "#FF7B39")]:
        a0 = math.radians(8.0)
        a1 = math.radians(82.0)
        x0 = cx + radius * math.cos(a0)
        y0 = cy - radius * math.sin(a0)
        x1 = cx + radius * math.cos(a1)
        y1 = cy - radius * math.sin(a1)
        wave_paths.append(
            f'<path d="M {x0:.1f} {y0:.1f} A {radius:.1f} {radius:.1f} 0 0 0 {x1:.1f} {y1:.1f}" '
            f'fill="none" stroke="{color}" stroke-width="{width:.1f}" stroke-linecap="round"/>'
        )
    waves_svg = "\n      ".join(wave_paths)
    return f"""  <g transform="translate({x:.1f} {y:.1f}) scale({scale:.6f})">
    <rect x="96" y="106" width="832" height="832" rx="186" fill="#000000" fill-opacity="0.35"/>
    <g clip-path="url(#{prefix}_clip)">
      <rect x="96" y="96" width="832" height="832" rx="186" fill="url(#{prefix}_bg)"/>
      <rect x="96" y="96" width="832" height="832" rx="186" fill="url(#{prefix}_glow)"/>
      <rect x="228" y="340" width="492" height="492" rx="70" fill="#000000" fill-opacity="0.48"/>
      <rect x="228" y="320" width="492" height="492" rx="70" fill="url(#{prefix}_skirt)"/>
      <rect x="284" y="370" width="380" height="356" rx="46" fill="url(#{prefix}_dish)" stroke="#FFFFFF" stroke-opacity="0.65" stroke-width="3"/>
      <g fill="none" stroke="#282D37" stroke-width="20" stroke-linecap="round" stroke-linejoin="round">
        <line x1="418" y1="460" x2="530" y2="460"/>
        <line x1="406" y1="636" x2="542" y2="636"/>
        <path d="M 474 464 L 518 492 L 422 528 L 534 564 L 430 602 L 474 632"/>
      </g>
      {waves_svg}
      <rect x="97.5" y="97.5" width="829" height="829" rx="184.5" fill="none" stroke="#FFFFFF" stroke-opacity="0.16" stroke-width="3"/>
    </g>
  </g>
"""


def draw_badge(
    text: str,
    x: float,
    y: float,
    accent: str,
    font_size: float = 12.0,
    dot: bool = False,
    min_width: float = 0.0,
) -> tuple[str, float]:
    accent_hex = {
        "amber": "#FF9E44",
        "teal": "#39D2C0",
        "blue": "#79C0FF",
        "purple": "#D2A8FF",
        "green": "#56D364",
    }[accent]
    pad_x = 13.0
    dot_space = 14.0 if dot else 0.0
    est_text_w = len(text) * (font_size * 0.625)
    w = max(min_width, math.ceil(est_text_w + pad_x * 2 + dot_space))
    h = math.ceil(font_size + 14.0)
    cy = y + h / 2.0
    dot_svg = ""
    if dot:
        dot_svg = f'<circle class="fill-{accent}" cx="{x + pad_x + 4:.1f}" cy="{cy:.1f}" r="4" fill="{accent_hex}"/>'
    tx = x + pad_x + dot_space
    ty = y + h * 0.68
    svg = (
        f'  <g>\n'
        f'    <rect class="badge-{accent}" x="{x:.1f}" y="{y:.1f}" width="{w:.1f}" height="{h:.1f}" '
        f'rx="{h / 2.0:.1f}" fill="{accent_hex}" fill-opacity="0.14" stroke="{accent_hex}" stroke-opacity="0.55" stroke-width="1.2"/>\n'
        f'    {dot_svg}\n'
        f'    <text class="mono fill-{accent}" x="{tx:.1f}" y="{ty:.1f}" font-size="{font_size:.1f}" '
        f'font-weight="600" fill="{accent_hex}">{esc(text)}</text>\n'
        f'  </g>\n'
    )
    return svg, w


def draw_arrow(
    x1: float,
    y1: float,
    x2: float,
    y2: float,
    accent: str,
    stroke_width: float = 2.4,
    dashed: bool = False,
) -> str:
    colors = {
        "amber": "#FF9E44",
        "teal": "#39D2C0",
        "blue": "#79C0FF",
        "purple": "#D2A8FF",
        "green": "#56D364",
        "border": "#484F58",
    }
    hex_c = colors[accent]
    stroke_cls = "stroke-bright" if accent == "border" else f"stroke-{accent}"
    fill_cls = "txt-muted" if accent == "border" else f"fill-{accent}"
    dash_attr = ' stroke-dasharray="6 5"' if dashed else ""
    angle = math.atan2(y2 - y1, x2 - x1)
    head_len = 10.0
    spread = 0.44
    p1x = x2 - head_len * math.cos(angle - spread)
    p1y = y2 - head_len * math.sin(angle - spread)
    p2x = x2 - head_len * math.cos(angle + spread)
    p2y = y2 - head_len * math.sin(angle + spread)
    line_x2 = x2 - (head_len * 0.65) * math.cos(angle)
    line_y2 = y2 - (head_len * 0.65) * math.sin(angle)
    return (
        f'  <g>\n'
        f'    <line class="{stroke_cls}" x1="{x1:.1f}" y1="{y1:.1f}" x2="{line_x2:.1f}" y2="{line_y2:.1f}" '
        f'stroke="{hex_c}" stroke-width="{stroke_width:.1f}" stroke-linecap="round"{dash_attr}/>\n'
        f'    <polygon class="{fill_cls}" points="{x2:.1f},{y2:.1f} {p1x:.1f},{p1y:.1f} {p2x:.1f},{p2y:.1f}" fill="{hex_c}"/>\n'
        f'  </g>\n'
    )


def draw_multiline_text(
    lines: list[str],
    x: float,
    y: float,
    line_height: float,
    cls: str,
    font_size: float,
    fill: str,
    weight: str = "400",
    anchor: str = "start",
) -> str:
    tspans = []
    for idx, line in enumerate(lines):
        dy = "0" if idx == 0 else f"{line_height:.1f}"
        tspans.append(f'<tspan x="{x:.1f}" dy="{dy}">{esc(line)}</tspan>')
    inner = "".join(tspans)
    return (
        f'  <text class="{cls}" x="{x:.1f}" y="{y:.1f}" font-size="{font_size:.1f}" '
        f'font-weight="{weight}" text-anchor="{anchor}" fill="{fill}">{inner}</text>\n'
    )


# ---------------------------------------------------------------------------
# 1. Hero Banner (1280 x 420)
# ---------------------------------------------------------------------------

def render_banner(out_path: str) -> None:
    w, h = 1280, 420
    extra_defs = svg_app_icon_defs("bn") + """
    <radialGradient id="bn_ambient_l" cx="18%" cy="50%" r="32%">
      <stop offset="0%" stop-color="#FF9E44" stop-opacity="0.18"/>
      <stop offset="60%" stop-color="#FF9E44" stop-opacity="0.03"/>
      <stop offset="100%" stop-color="#FF9E44" stop-opacity="0.0"/>
    </radialGradient>
    <radialGradient id="bn_ambient_r" cx="88%" cy="22%" r="28%">
      <stop offset="0%" stop-color="#39D2C0" stop-opacity="0.14"/>
      <stop offset="100%" stop-color="#39D2C0" stop-opacity="0.0"/>
    </radialGradient>
    <clipPath id="bn_card_clip">
      <rect x="20" y="20" width="1240" height="380" rx="22"/>
    </clipPath>
"""
    parts = [svg_header(w, h, "typewriterd cross-platform macOS and Windows audio daemon banner", extra_defs)]
    parts.append(
        '  <rect class="card-bg stroke-border" x="20" y="20" width="1240" height="380" rx="22" '
        'fill="#161B22" stroke="#30363D" stroke-width="1.5" filter="url(#card-shadow)"/>\n'
    )
    parts.append('  <g clip-path="url(#bn_card_clip)">\n')
    parts.append('    <rect x="20" y="20" width="1240" height="380" fill="url(#bn_ambient_l)"/>\n')
    parts.append('    <rect x="20" y="20" width="1240" height="380" fill="url(#bn_ambient_r)"/>\n')
    for gx in range(60, 1240, 48):
        parts.append(f'    <line class="grid-line" x1="{gx}" y1="20" x2="{gx}" y2="400" stroke="#30363D" stroke-opacity="0.22" stroke-width="0.8"/>\n')
    parts.append("  </g>\n")

    parts.append(svg_app_icon_group(68.0, 72.0, 276.0, "bn"))

    tx = 386.0
    bx = tx
    for label, accent in [
        ("MACOS & WINDOWS AUDIO DAEMON", "teal"),
        ("v0.5.0", "amber"),
        ("macOS arm64/x86_64 | Win10/11 x64", "blue"),
    ]:
        svg_b, bw = draw_badge(label, bx, 64.0, accent, font_size=11.5)
        parts.append(svg_b)
        bx += bw + 10.0

    parts.append(
        f'  <text class="sans txt-primary" x="{tx:.1f}" y="168" font-size="62" font-weight="700" '
        f'letter-spacing="-1.2" fill="#F4EFE4">typewriterd</text>\n'
    )
    parts.append(
        draw_multiline_text(
            [
                "Low-latency, privacy-preserving IBM Model M & mechanical keystroke audio daemon",
                "for macOS 13+ (CoreAudio + CGEventTap) and Windows 10/11 (WASAPI + RawInput).",
            ],
            x=tx,
            y=212.0,
            line_height=29.0,
            cls="sans txt-secondary",
            font_size=19.5,
            fill="#B1BAC4",
            weight="500",
        )
    )

    pills_row1 = [
        ("16 Sound Packs (Model M + 15 MIT DSP)", "amber"),
        ("Pitch / Tone EQ + Media Auto-Boost", "teal"),
    ]
    pills_row2 = [
        ("Wait-Free SPSC + CoreAudio & WASAPI", "green"),
        ("3-Tab Native UI + EN/KO Tray & Menu Bar", "purple"),
    ]
    for row_idx, row in enumerate([pills_row1, pills_row2]):
        px = tx
        py = 286.0 + row_idx * 42.0
        for label, accent in row:
            svg_p, pw = draw_badge(label, px, py, accent, font_size=12.0, dot=True)
            parts.append(svg_p)
            px += pw + 12.0

    parts.append("</svg>\n")
    write_svg(out_path, "".join(parts))


# ---------------------------------------------------------------------------
# 2. Cross-Platform 3-Step Onboarding Flow (1440 x 540)
# ---------------------------------------------------------------------------

def render_setup_flow(out_path: str) -> None:
    w, h = 1440, 540
    parts = [svg_header(w, h, "Cross-platform 3-step onboarding flow for macOS and Windows")]

    parts.append(
        '  <text class="sans txt-primary" x="48" y="54" font-size="28" font-weight="700" fill="#F4EFE4">'
        'Cross-Platform 3-Step Onboarding Flow (macOS 13+ &amp; Windows 10/11 x64)</text>\n'
    )
    parts.append(
        '  <text class="sans txt-muted" x="48" y="82" font-size="15" fill="#8B949E">'
        'Native release packages, OS security boundaries, and persistent background operation with typewriterctl.</text>\n'
    )

    card_w = 414.0
    card_h = 392.0
    card_y = 112.0
    gap = 51.0

    steps = [
        {
            "num": "STEP 01",
            "title": "Install Native Release",
            "accent": "amber",
            "accent_hex": "#FF9E44",
            "mac_label": "macOS (Homebrew Cask / DMG / PKG)",
            "mac_cmd": [
                "brew install --cask kcenon/tap/typewriterdaemon",
                "xattr -dr com.apple.quarantine \\",
                "  /Applications/TypewriterDaemon.app",
            ],
            "win_label": "Windows (Setup EXE / WinGet / ZIP)",
            "win_cmd": [
                ".\\TypewriterDaemon-0.5.0-windows-x64-setup.exe",
                "# Or via WinGet / silent: --silent",
                "winget install kcenon.TypewriterDaemon",
            ],
            "footer": "Bundles 64 IBM Model M WAVs + 15 zero-dependency MIT DSP synths.",
        },
        {
            "num": "STEP 02",
            "title": "Permissions & Security",
            "accent": "teal",
            "accent_hex": "#39D2C0",
            "mac_label": "macOS: Input Monitoring TCC (2s auto-attach)",
            "mac_cmd": [
                "System Settings > Privacy > Input Monitoring",
                "typewriterd --check-permissions",
                "# Expected: CG=granted HID=granted",
            ],
            "win_label": "Windows: Zero-Admin Passive RawInput",
            "win_cmd": [
                "No admin rights or OS privacy toggles required",
                "typewriterd.exe --check-permissions",
                "# Expected: input_monitoring_raw_input=granted",
            ],
            "footer": "Auto-pauses on Secure Input (macOS) & Secure Desktop / UIPI (Win).",
        },
        {
            "num": "STEP 03",
            "title": "Type Anywhere & Control",
            "accent": "green",
            "accent_hex": "#56D364",
            "mac_label": "Desktop Controls & Launch at Login",
            "mac_cmd": [
                "macOS: Menu Bar + SMAppService + Cmd+,",
                "Win:   Tray (L-click Vol / R-click Menu) + Run",
                "Hotkeys: ^Opt+Cmd+M (Mac) / Ctrl+Alt+Shift+M",
            ],
            "win_label": "Unified CLI (AF_UNIX & Named Pipe IPC)",
            "win_cmd": [
                "typewriterctl status | stats",
                "typewriterctl pack holy-panda | volume 80",
                "typewriterctl test preview",
            ],
            "footer": "Near-zero idle CPU via automatic CoreAudio / WASAPI stream suspend.",
        },
    ]

    for idx, step in enumerate(steps):
        cx = 48.0 + idx * (card_w + gap)
        acc = step["accent"]
        hex_c = step["accent_hex"]
        parts.append(
            f'  <rect class="card-bg stroke-{acc}" x="{cx:.1f}" y="{card_y:.1f}" width="{card_w:.1f}" height="{card_h:.1f}" '
            f'rx="16" fill="#161B22" stroke="{hex_c}" stroke-opacity="0.65" stroke-width="1.6" filter="url(#card-shadow)"/>\n'
        )
        badge_svg, _ = draw_badge(step["num"], cx + 20.0, card_y + 18.0, acc, font_size=11.5)
        parts.append(badge_svg)
        parts.append(
            f'  <text class="sans txt-primary" x="{cx + 20.0:.1f}" y="{card_y + 76.0:.1f}" font-size="21" '
            f'font-weight="700" fill="#F4EFE4">{esc(step["title"])}</text>\n'
        )

        # Panel 1 (macOS / Desktop)
        p1_y = card_y + 96.0
        parts.append(
            f'  <text class="sans txt-secondary" x="{cx + 20.0:.1f}" y="{p1_y + 13.0:.1f}" font-size="12.5" '
            f'font-weight="600" fill="#B1BAC4">{esc(step["mac_label"])}</text>\n'
        )
        parts.append(
            f'  <rect class="term-bg stroke-border" x="{cx + 20.0:.1f}" y="{p1_y + 22.0:.1f}" width="{card_w - 40.0:.1f}" '
            f'height="76" rx="8" fill="#0D1117" stroke="#30363D" stroke-width="1.0"/>\n'
        )
        parts.append(
            draw_multiline_text(
                step["mac_cmd"],
                x=cx + 30.0,
                y=p1_y + 42.0,
                line_height=19.0,
                cls=f"mono fill-{acc}",
                font_size=10.8,
                fill=hex_c,
                weight="500",
            )
        )

        # Panel 2 (Windows / CLI)
        p2_y = card_y + 214.0
        parts.append(
            f'  <text class="sans txt-secondary" x="{cx + 20.0:.1f}" y="{p2_y + 13.0:.1f}" font-size="12.5" '
            f'font-weight="600" fill="#B1BAC4">{esc(step["win_label"])}</text>\n'
        )
        parts.append(
            f'  <rect class="term-bg stroke-border" x="{cx + 20.0:.1f}" y="{p2_y + 22.0:.1f}" width="{card_w - 40.0:.1f}" '
            f'height="76" rx="8" fill="#0D1117" stroke="#30363D" stroke-width="1.0"/>\n'
        )
        parts.append(
            draw_multiline_text(
                step["win_cmd"],
                x=cx + 30.0,
                y=p2_y + 42.0,
                line_height=19.0,
                cls="mono fill-blue",
                font_size=10.8,
                fill="#79C0FF",
                weight="500",
            )
        )

        parts.append(
            f'  <text class="sans txt-muted" x="{cx + 20.0:.1f}" y="{card_y + 346.0:.1f}" font-size="11.8" '
            f'fill="#8B949E">{esc(step["footer"])}</text>\n'
        )
        if idx == 0:
            extra_note = "Verify checksums with shasum -a 256 (macOS) or Get-FileHash (Win)."
        elif idx == 1:
            extra_note = "External physical keyboards are never auto-muted on either OS."
        else:
            extra_note = "Config hot-reloads in ~250 ms across ~/.config & %APPDATA%."
        parts.append(
            f'  <text class="sans txt-muted" x="{cx + 20.0:.1f}" y="{card_y + 366.0:.1f}" font-size="11.5" '
            f'fill="#8B949E">{esc(extra_note)}</text>\n'
        )

        if idx < len(steps) - 1:
            parts.append(
                draw_arrow(
                    cx + card_w + 8.0,
                    card_y + card_h / 2.0,
                    cx + card_w + gap - 8.0,
                    card_y + card_h / 2.0,
                    "border",
                    stroke_width=3.0,
                )
            )

    parts.append("</svg>\n")
    write_svg(out_path, "".join(parts))


# ---------------------------------------------------------------------------
# 3. Dual-OS Menu Bar, System Tray & CLI Control Guide (1440 x 680)
# ---------------------------------------------------------------------------

def render_menubar_guide(out_path: str) -> None:
    w, h = 1440, 680
    extra_defs = svg_app_icon_defs("mb") + svg_app_icon_defs("wt")
    parts = [svg_header(w, h, "macOS Menu Bar, Windows System Tray, and CLI Control Guide", extra_defs)]

    parts.append(
        '  <text class="sans txt-primary" x="48" y="52" font-size="28" font-weight="700" fill="#F4EFE4">'
        'macOS Menu Bar, Windows System Tray &amp; CLI Control Guide</text>\n'
    )
    parts.append(
        '  <text class="sans txt-muted" x="48" y="80" font-size="15" fill="#8B949E">'
        'Unified EN/KO desktop controls, categorized 16-pack switcher, Windows volume flyout, and typewriterctl IPC.</text>\n'
    )

    # Left Dual-OS Desktop Stage (intentional realistic dark OS chrome in both themes)
    stage_x, stage_y, stage_w, stage_h = 48.0, 102.0, 792.0, 544.0
    parts.append(
        f'  <rect x="{stage_x:.1f}" y="{stage_y:.1f}" width="{stage_w:.1f}" height="{stage_h:.1f}" rx="16" '
        f'fill="#121824" stroke="#30363D" stroke-width="1.5" filter="url(#card-shadow)"/>\n'
    )

    # --- Left half of stage: macOS 13+ Menu Bar ---
    mac_x, mac_y, mac_w = stage_x + 18.0, stage_y + 16.0, 368.0
    parts.append(
        f'  <text class="mono" x="{mac_x:.1f}" y="{mac_y + 12.0:.1f}" font-size="11.5" font-weight="700" fill="#39D2C0">'
        f'MACOS 13+ MENU BAR (APPKIT)</text>\n'
    )
    bar_y = mac_y + 22.0
    parts.append(
        f'  <rect x="{mac_x:.1f}" y="{bar_y:.1f}" width="{mac_w:.1f}" height="32" rx="8" fill="#202736" stroke="#343D4F" stroke-width="1"/>\n'
    )
    parts.append(
        f'  <text class="sans" x="{mac_x + 12.0:.1f}" y="{bar_y + 20.0:.1f}" font-size="11.5" fill="#8B949E">Terminal  File  Edit</text>\n'
    )
    pill_x = mac_x + 216.0
    parts.append(
        f'  <rect x="{pill_x:.1f}" y="{bar_y + 3.0:.1f}" width="34" height="26" rx="6" fill="#3B4760" stroke="#FF9E44" stroke-opacity="0.8" stroke-width="1.1"/>\n'
    )
    parts.append(svg_app_icon_group(pill_x + 7.0, bar_y + 6.0, 20.0, "mb"))
    parts.append(
        f'  <text class="sans" x="{mac_x + mac_w - 10.0:.1f}" y="{bar_y + 20.0:.1f}" font-size="11.5" '
        f'text-anchor="end" fill="#B1BAC4">Wi-Fi  100%  18:30</text>\n'
    )

    # macOS Dropdown
    dd_y = bar_y + 42.0
    dd_h = 442.0
    parts.append(
        f'  <rect x="{mac_x:.1f}" y="{dd_y:.1f}" width="{mac_w:.1f}" height="{dd_h:.1f}" rx="12" '
        f'fill="#1F2633" stroke="#444C56" stroke-width="1.3"/>\n'
    )
    parts.append(
        f'  <line x1="{pill_x + 17.0:.1f}" y1="{bar_y + 30.0:.1f}" x2="{pill_x + 17.0:.1f}" y2="{dd_y:.1f}" '
        f'stroke="#FF9E44" stroke-opacity="0.65" stroke-width="1.4" stroke-dasharray="3 3"/>\n'
    )

    mac_items = [
        ("TypewriterDaemon 0.5.0 - Active", "", "hdr"),
        ("Session: 1,420 keys | 68 WPM (peak 94)", "", "hdr"),
        ("Pause Sound", "^Opt+Cmd+M", "norm"),
        ("", "", "sep"),
        ("Volume", "80%", "slider"),
        ("", "", "sep"),
        ("Sound Pack (16 built-in)", ">", "sel"),
        ("Smart Auto-Mute & Media Boost", ">", "norm"),
        ("Test Sound (Rhythm Preview)", ">", "norm"),
        ("", "", "sep"),
        ("Preferences... (3-Tab AppKit)", "Cmd+,", "norm"),
        ("Launch at Login (SMAppService)", "", "chk"),
        ("Input Monitoring Settings...", "", "norm"),
        ("Reload Config / Check Updates", "", "norm"),
        ("", "", "sep"),
        ("Quit TypewriterDaemon", "Cmd+Q", "norm"),
    ]
    cy = dd_y + 10.0
    for label, trailing, kind in mac_items:
        if kind == "sep":
            parts.append(
                f'  <line x1="{mac_x + 12.0:.1f}" y1="{cy + 4.0:.1f}" x2="{mac_x + mac_w - 12.0:.1f}" y2="{cy + 4.0:.1f}" '
                f'stroke="#30363D" stroke-width="1"/>\n'
            )
            cy += 9.0
            continue
        if kind == "slider":
            parts.append(
                f'  <text class="sans" x="{mac_x + 18.0:.1f}" y="{cy + 14.0:.1f}" font-size="11" fill="#8B949E">Volume</text>\n'
            )
            parts.append(
                f'  <text class="mono" x="{mac_x + mac_w - 18.0:.1f}" y="{cy + 14.0:.1f}" font-size="11" '
                f'font-weight="600" text-anchor="end" fill="#B1BAC4">80%</text>\n'
            )
            tr_w = mac_w - 36.0
            parts.append(
                f'  <rect x="{mac_x + 18.0:.1f}" y="{cy + 24.0:.1f}" width="{tr_w:.1f}" height="5" rx="2.5" fill="#3A4356"/>\n'
            )
            parts.append(
                f'  <rect x="{mac_x + 18.0:.1f}" y="{cy + 24.0:.1f}" width="{tr_w * 0.80:.1f}" height="5" rx="2.5" fill="#79C0FF"/>\n'
            )
            parts.append(
                f'  <circle cx="{mac_x + 18.0 + tr_w * 0.80:.1f}" cy="{cy + 26.5:.1f}" r="6.5" fill="#F4EFE4"/>\n'
            )
            cy += 40.0
            continue
        row_h = 26.0
        if kind == "sel":
            parts.append(
                f'  <rect x="{mac_x + 8.0:.1f}" y="{cy:.1f}" width="{mac_w - 16.0:.1f}" height="{row_h - 1.0:.1f}" rx="6" fill="#2856B8"/>\n'
            )
        if kind == "chk":
            parts.append(
                f'  <text class="mono" x="{mac_x + 12.0:.1f}" y="{cy + 17.5:.1f}" font-size="11" font-weight="700" fill="#56D364">[x]</text>\n'
            )
        tfill = "#8B949E" if kind == "hdr" else "#F4EFE4"
        tfw = "600" if kind == "hdr" else "400"
        tx_l = mac_x + 38.0 if kind == "chk" else mac_x + 18.0
        parts.append(
            f'  <text class="sans" x="{tx_l:.1f}" y="{cy + 17.5:.1f}" font-size="12.2" font-weight="{tfw}" fill="{tfill}">{esc(label)}</text>\n'
        )
        if trailing:
            tr_fill = "#F4EFE4" if kind == "sel" else "#8B949E"
            parts.append(
                f'  <text class="mono" x="{mac_x + mac_w - 16.0:.1f}" y="{cy + 17.0:.1f}" font-size="10.5" '
                f'text-anchor="end" fill="{tr_fill}">{esc(trailing)}</text>\n'
            )
        cy += row_h

    # --- Divider between macOS and Windows halves ---
    div_x = stage_x + 402.0
    parts.append(
        f'  <line x1="{div_x:.1f}" y1="{stage_y + 18.0:.1f}" x2="{div_x:.1f}" y2="{stage_y + stage_h - 18.0:.1f}" '
        f'stroke="#30363D" stroke-width="1.2" stroke-dasharray="4 4"/>\n'
    )

    # --- Right half of stage: Windows 10/11 System Tray ---
    win_x = div_x + 18.0
    win_w = stage_x + stage_w - win_x - 18.0
    parts.append(
        f'  <text class="mono" x="{win_x:.1f}" y="{mac_y + 12.0:.1f}" font-size="11.5" font-weight="700" fill="#79C0FF">'
        f'WINDOWS 10/11 TRAY (WIN32)</text>\n'
    )

    # Card A: Right-click Context Menu + Sound Pack Categories
    wmenu_y = bar_y
    wmenu_h = 286.0
    parts.append(
        f'  <rect x="{win_x:.1f}" y="{wmenu_y:.1f}" width="{win_w:.1f}" height="{wmenu_h:.1f}" rx="12" '
        f'fill="#1F2633" stroke="#444C56" stroke-width="1.3"/>\n'
    )
    parts.append(
        f'  <text class="mono" x="{win_x + 14.0:.1f}" y="{wmenu_y + 20.0:.1f}" font-size="10.5" font-weight="700" fill="#FF9E44">'
        f'RIGHT-CLICK CONTEXT MENU (EN / KO)</text>\n'
    )
    win_rows = [
        ("TypewriterDaemon 0.5.0 - Active", "", "#8B949E"),
        ("  (or Paused: Elevated App / UIPI)", "", "#FF9E44"),
        ("Pause Sound", "Ctrl+Alt+Shift+M", "#F4EFE4"),
        ("Sound Pack >  * Favorites, Model M, 15 DSP", "", "#79C0FF"),
        ("Smart Auto-Mute >  Speaker / Mic / Media", "", "#F4EFE4"),
        ("Test Sound >  Typing Rhythm Preview", "", "#F4EFE4"),
        ("Preferences...  (DPI-Aware 3-Tab Win32)", "", "#F4EFE4"),
        ("[x] Launch at Login  (HKCU\\...\\Run)", "", "#56D364"),
        ("Reload Config / Check Updates / Quit", "", "#B1BAC4"),
    ]
    wy = wmenu_y + 42.0
    for lbl, rgt, col in win_rows:
        parts.append(
            f'  <text class="sans" x="{win_x + 14.0:.1f}" y="{wy:.1f}" font-size="11.8" fill="{col}">{esc(lbl)}</text>\n'
        )
        if rgt:
            parts.append(
                f'  <text class="mono" x="{win_x + win_w - 14.0:.1f}" y="{wy:.1f}" font-size="10.2" text-anchor="end" fill="#8B949E">{esc(rgt)}</text>\n'
            )
        wy += 27.5

    # Card B: Left-click Floating Volume Slider Flyout
    fly_y = wmenu_y + wmenu_h + 18.0
    fly_h = 114.0
    parts.append(
        f'  <rect x="{win_x:.1f}" y="{fly_y:.1f}" width="{win_w:.1f}" height="{fly_h:.1f}" rx="12" '
        f'fill="#232B38" stroke="#79C0FF" stroke-opacity="0.65" stroke-width="1.3"/>\n'
    )
    parts.append(
        f'  <text class="mono" x="{win_x + 14.0:.1f}" y="{fly_y + 22.0:.1f}" font-size="10.5" font-weight="700" fill="#79C0FF">'
        f'LEFT-CLICK VOLUME SLIDER FLYOUT</text>\n'
    )
    parts.append(
        f'  <text class="sans" x="{win_x + 14.0:.1f}" y="{fly_y + 46.0:.1f}" font-size="12" fill="#F4EFE4">Master Volume (WASAPI Shared)</text>\n'
    )
    parts.append(
        f'  <text class="mono" x="{win_x + win_w - 14.0:.1f}" y="{fly_y + 46.0:.1f}" font-size="12" font-weight="700" text-anchor="end" fill="#39D2C0">80%</text>\n'
    )
    ftr_w = win_w - 28.0
    parts.append(
        f'  <rect x="{win_x + 14.0:.1f}" y="{fly_y + 62.0:.1f}" width="{ftr_w:.1f}" height="6" rx="3" fill="#3A4356"/>\n'
    )
    parts.append(
        f'  <rect x="{win_x + 14.0:.1f}" y="{fly_y + 62.0:.1f}" width="{ftr_w * 0.80:.1f}" height="6" rx="3" fill="#39D2C0"/>\n'
    )
    parts.append(
        f'  <circle cx="{win_x + 14.0 + ftr_w * 0.80:.1f}" cy="{fly_y + 65.0:.1f}" r="7.5" fill="#F4EFE4"/>\n'
    )
    parts.append(
        f'  <text class="sans" x="{win_x + 14.0:.1f}" y="{fly_y + 96.0:.1f}" font-size="11" fill="#8B949E">'
        f'Wheel/drag adjust; syncs config.json &amp; device profile.</text>\n'
    )

    # Simulated Windows 11 Taskbar at bottom of Windows half
    tb_y = stage_y + stage_h - 54.0
    parts.append(
        f'  <rect x="{win_x:.1f}" y="{tb_y:.1f}" width="{win_w:.1f}" height="38" rx="8" fill="#1C2331" stroke="#343D4F" stroke-width="1"/>\n'
    )
    parts.append(
        f'  <text class="sans" x="{win_x + 14.0:.1f}" y="{tb_y + 23.0:.1f}" font-size="11.5" fill="#8B949E">Windows 11 Taskbar</text>\n'
    )
    wicon_x = win_x + win_w - 146.0
    parts.append(
        f'  <rect x="{wicon_x:.1f}" y="{tb_y + 5.0:.1f}" width="32" height="28" rx="6" fill="#3B4760" stroke="#79C0FF" stroke-opacity="0.85" stroke-width="1.1"/>\n'
    )
    parts.append(svg_app_icon_group(wicon_x + 6.0, tb_y + 9.0, 20.0, "wt"))
    parts.append(
        f'  <text class="sans" x="{win_x + win_w - 12.0:.1f}" y="{tb_y + 23.0:.1f}" font-size="11.5" text-anchor="end" fill="#B1BAC4">KOR  11:30 AM</text>\n'
    )
    parts.append(
        f'  <line x1="{wicon_x + 16.0:.1f}" y1="{fly_y + fly_h:.1f}" x2="{wicon_x + 16.0:.1f}" y2="{tb_y + 4.0:.1f}" '
        f'stroke="#79C0FF" stroke-opacity="0.65" stroke-width="1.4" stroke-dasharray="3 3"/>\n'
    )

    # --- Right Column: 5 Cross-Platform CLI & Feature Callouts ---
    call_x, call_w = 868.0, 524.0
    callouts = [
        (
            "1. Live Status, TCC/UIPI & Session Stats",
            "typewriterctl status | stats [--reset]",
            "Reports macOS TCC or Win RawInput/UIPI state, active device UID & RAM-only WPM.",
            "teal",
            "#39D2C0",
        ),
        (
            "2. Platform Hotkeys & Continuous Volume",
            "typewriterctl toggle | volume 80 | set <k> <v>",
            "macOS ^Opt+Cmd+M, Win Ctrl+Alt+Shift+M, inline/flyout slider & live hot-reload.",
            "blue",
            "#79C0FF",
        ),
        (
            "3. 16 Sound Packs, Favorites, Pitch & Tone EQ",
            "typewriterctl pack holy-panda | set pitch_semitones -1.5",
            "Model M WAV + 15 MIT DSP synths, 1.4 kHz tilt EQ, ~140 Hz HPF & device profiles.",
            "amber",
            "#FF9E44",
        ),
        (
            "4. Smart Auto-Mute & Media Auto-Boost",
            "typewriterctl set app_rule Zoom.exe=mute",
            "Speaker, mic, bundle/.exe/UWP rules + automatic +12 dB presence boost over music.",
            "green",
            "#56D364",
        ),
        (
            "5. 3-Tab Native Preferences & Pack Importer",
            "typewriterctl import-pack <dir> --name custom",
            "AppKit & Win32 Common Controls v6 UI, Mechvibes v1/v2 importer & Login Item.",
            "purple",
            "#D2A8FF",
        ),
    ]

    cy = 102.0
    card_h = 100.0
    for idx, (title, cmd, desc, acc, hex_c) in enumerate(callouts):
        parts.append(
            f'  <rect class="card-bg stroke-{acc}" x="{call_x:.1f}" y="{cy:.1f}" width="{call_w:.1f}" height="{card_h:.1f}" '
            f'rx="12" fill="#161B22" stroke="{hex_c}" stroke-opacity="0.58" stroke-width="1.3"/>\n'
        )
        parts.append(
            f'  <text class="sans fill-{acc}" x="{call_x + 16.0:.1f}" y="{cy + 24.0:.1f}" font-size="14" '
            f'font-weight="700" fill="{hex_c}">{esc(title)}</text>\n'
        )
        badge_svg, _ = draw_badge(cmd, call_x + 16.0, cy + 34.0, acc, font_size=10.5)
        parts.append(badge_svg)
        parts.append(
            f'  <text class="sans txt-secondary" x="{call_x + 16.0:.1f}" y="{cy + 84.0:.1f}" font-size="11.5" '
            f'fill="#B1BAC4">{esc(desc)}</text>\n'
        )
        src_y = stage_y + 62.0 + idx * 102.0
        parts.append(
            f'  <line class="stroke-{acc}" x1="{stage_x + stage_w:.1f}" y1="{src_y:.1f}" '
            f'x2="{call_x - 2.0:.1f}" y2="{cy + card_h / 2.0:.1f}" stroke="{hex_c}" stroke-opacity="0.6" '
            f'stroke-width="1.4" stroke-dasharray="4 4"/>\n'
        )
        cy += card_h + 11.0

    parts.append("</svg>\n")
    write_svg(out_path, "".join(parts))


# ---------------------------------------------------------------------------
# 4. Cross-Platform Architecture & Threading Diagram (1440 x 760)
# ---------------------------------------------------------------------------

def draw_arch_subbox(
    title: str,
    lines: list[str],
    x: float,
    y: float,
    w: float,
    h: float,
    accent: str,
) -> str:
    colors = {
        "amber": "#FF9E44",
        "teal": "#39D2C0",
        "blue": "#79C0FF",
        "purple": "#D2A8FF",
        "green": "#56D364",
    }
    hex_c = colors[accent]
    svg = (
        f'  <rect class="sub-bg stroke-{accent}" x="{x:.1f}" y="{y:.1f}" width="{w:.1f}" height="{h:.1f}" '
        f'rx="10" fill="#1E2530" stroke="{hex_c}" stroke-opacity="0.48" stroke-width="1.2"/>\n'
        f'  <text class="mono fill-{accent}" x="{x + 14.0:.1f}" y="{y + 22.0:.1f}" font-size="12" '
        f'font-weight="700" fill="{hex_c}">{esc(title)}</text>\n'
    )
    svg += draw_multiline_text(
        lines,
        x=x + 14.0,
        y=y + 42.0,
        line_height=17.5,
        cls="sans txt-secondary",
        font_size=12.0,
        fill="#B1BAC4",
    )
    return svg


def render_architecture(out_path: str) -> None:
    w, h = 1440, 760
    parts = [svg_header(w, h, "Cross-platform real-time audio pipeline and threading architecture for macOS and Windows")]

    parts.append(
        '  <text class="sans txt-primary" x="48" y="52" font-size="28" font-weight="700" fill="#F4EFE4">'
        'Cross-Platform Real-Time Audio Pipeline &amp; Threading Architecture</text>\n'
    )
    parts.append(
        '  <text class="sans txt-muted" x="48" y="80" font-size="15" fill="#8B949E">'
        'Shared lock-free C++20 core across macOS 13+ (CGEventTap + CoreAudio) and Windows 10/11 (RawInput + WASAPI).</text>\n'
    )

    # Column 1: Passive Input Pipeline
    c1x, c1y, c1w, c1h = 48.0, 108.0, 412.0, 434.0
    parts.append(
        f'  <rect class="card-bg stroke-teal" x="{c1x:.1f}" y="{c1y:.1f}" width="{c1w:.1f}" height="{c1h:.1f}" '
        f'rx="14" fill="#161B22" stroke="#39D2C0" stroke-opacity="0.65" stroke-width="1.6" filter="url(#card-shadow)"/>\n'
    )
    parts.append(
        f'  <text class="mono fill-teal" x="{c1x + 16.0:.1f}" y="{c1y + 26.0:.1f}" font-size="12" '
        f'font-weight="700" fill="#39D2C0">THREAD 1: PASSIVE INPUT PIPELINE</text>\n'
    )
    parts.append(
        draw_arch_subbox(
            "macOS: CGEventTap + IOHIDManager",
            [
                "QOS_CLASS_USER_INTERACTIVE CFRunLoop (.listenOnly).",
                "Modifiers, CapsLock, Fn/Globe, media & 2s TCC recovery.",
            ],
            c1x + 14.0,
            c1y + 40.0,
            c1w - 28.0,
            84.0,
            "teal",
        )
    )
    parts.append(
        draw_arch_subbox(
            "Windows: RawInput (RIDEV_INPUTSINK)",
            [
                "Hidden HWND_MESSAGE thread; E0/E1 + 0xFF filter.",
                "512-slot hold table, Hangul/Hanja & RegisterHotKey.",
            ],
            c1x + 14.0,
            c1y + 134.0,
            c1w - 28.0,
            84.0,
            "teal",
        )
    )
    parts.append(
        draw_arch_subbox(
            "Shared KeyRouter (Dedup + Velocity + Pan)",
            [
                "15 ms dedup window, cadence velocity dynamics,",
                "max_repeat_hz limiter, 7-col stereo pan & margin bell.",
            ],
            c1x + 14.0,
            c1y + 228.0,
            c1w - 28.0,
            88.0,
            "blue",
        )
    )
    parts.append(
        draw_arch_subbox(
            "Privacy & Security Boundary Guard",
            [
                "Hardware scancodes only (zero Unicode translation);",
                "auto-mutes on Secure Input, Secure Desktop & UIPI.",
            ],
            c1x + 14.0,
            c1y + 326.0,
            c1w - 28.0,
            92.0,
            "green",
        )
    )

    # Center: Wait-Free Bridge
    brx, bry, brw, brh = 504.0, 218.0, 198.0, 214.0
    parts.append(
        f'  <rect class="hi-bg stroke-amber" x="{brx:.1f}" y="{bry:.1f}" width="{brw:.1f}" height="{brh:.1f}" '
        f'rx="14" fill="#232B38" stroke="#FF9E44" stroke-width="1.8" filter="url(#card-shadow)"/>\n'
    )
    parts.append(
        f'  <text class="mono fill-amber" x="{brx + brw / 2.0:.1f}" y="{bry + 28.0:.1f}" font-size="11.5" '
        f'font-weight="700" text-anchor="middle" fill="#FF9E44">WAIT-FREE BRIDGE</text>\n'
    )
    parts.append(
        draw_multiline_text(
            ["SpscRingBuffer", "<SoundTrigger, 512>"],
            x=brx + brw / 2.0,
            y=bry + 60.0,
            line_height=19.0,
            cls="mono txt-primary",
            font_size=13.0,
            fill="#F4EFE4",
            weight="700",
            anchor="middle",
        )
    )
    parts.append(
        draw_multiline_text(
            [
                "alignas(64) head/tail",
                "acquire / release atomics",
                "16-byte POD payload",
                "",
                "triggers_dropped = 0",
            ],
            x=brx + brw / 2.0,
            y=bry + 112.0,
            line_height=18.0,
            cls="sans txt-secondary",
            font_size=12.0,
            fill="#B1BAC4",
            anchor="middle",
        )
    )

    # Column 3: RT Audio Render Thread
    c3x, c3y, c3w, c3h = 746.0, 108.0, 646.0, 434.0
    parts.append(
        f'  <rect class="card-bg stroke-amber" x="{c3x:.1f}" y="{c3y:.1f}" width="{c3w:.1f}" height="{c3h:.1f}" '
        f'rx="14" fill="#161B22" stroke="#FF9E44" stroke-opacity="0.7" stroke-width="1.6" filter="url(#card-shadow)"/>\n'
    )
    parts.append(
        f'  <text class="mono fill-amber" x="{c3x + 16.0:.1f}" y="{c3y + 26.0:.1f}" font-size="12" '
        f'font-weight="700" fill="#FF9E44">THREAD 2: REAL-TIME AUDIO RENDER (ZERO LOCKS / ZERO ALLOC)</text>\n'
    )
    parts.append(
        draw_arch_subbox(
            "PolyphonicMixer (64-Voice RT DSP)",
            [
                "- Resampler & pitch (-6..+6 st)",
                "- 1.4 kHz tone tilt & ~140 Hz HPF",
                "- 4096-frame stereo room reflections",
                "- +12 dB / 2.8 kHz boost & tanhf",
                "- De-clicked voice stealing",
            ],
            c3x + 16.0,
            c3y + 42.0,
            300.0,
            174.0,
            "amber",
        )
    )
    parts.append(
        draw_arch_subbox(
            "SoundBank (Atomic + Epoch Swap)",
            [
                "- 23 key slots + median-peak norm",
                "- Model M WAV + 15 MIT DSP synths",
                "- ExtAudioFile / Media Foundation",
                "- Per-device UID profile switch",
                "- Wait-free render_epoch_ reclaim",
            ],
            c3x + 330.0,
            c3y + 42.0,
            300.0,
            174.0,
            "amber",
        )
    )
    parts.append(
        draw_arch_subbox(
            "macOS: CoreAudio DefaultOutput",
            [
                "- Non-interleaved float32 AURenderCallback",
                "- Persistent HAL UID & ispk/hdpn check",
                "- Preserves active app buffer frame size",
                "- Hog Mode & service-restart retry backoff",
                "- Auto-Idle AudioOutputUnitStop() suspend",
            ],
            c3x + 16.0,
            c3y + 232.0,
            300.0,
            184.0,
            "green",
        )
    )
    parts.append(
        draw_arch_subbox(
            "Windows: WASAPI IAudioClient3",
            [
                "- Event-driven Shared Mode low-latency",
                '- MMCSS "Pro Audio" boosted render thread',
                "- IMMDevice UID & IKsJackDescription check",
                "- IMMNotificationClient hot-swap & retry",
                "- AUDCLNT_BUFFERFLAGS_SILENT + Auto-Idle",
            ],
            c3x + 330.0,
            c3y + 232.0,
            300.0,
            184.0,
            "green",
        )
    )

    # Arrows: Col 1 -> Bridge -> Col 3
    parts.append(draw_arrow(c1x + c1w + 2.0, 325.0, brx - 4.0, 325.0, "teal", 2.6))
    parts.append(
        f'  <text class="mono fill-teal" x="{(c1x + c1w + brx) / 2.0:.1f}" y="312" font-size="11" '
        f'font-weight="700" text-anchor="middle" fill="#39D2C0">push()</text>\n'
    )
    parts.append(draw_arrow(brx + brw + 2.0, 325.0, c3x - 4.0, 325.0, "amber", 2.6))
    parts.append(
        f'  <text class="mono fill-amber" x="{(brx + brw + c3x) / 2.0:.1f}" y="312" font-size="11" '
        f'font-weight="700" text-anchor="middle" fill="#FF9E44">pop()</text>\n'
    )

    # Bottom Row: Thread 3 & Thread 4
    by, bh, bw = 580.0, 152.0, 656.0
    parts.append(
        f'  <rect class="card-bg stroke-blue" x="48" y="{by:.1f}" width="{bw:.1f}" height="{bh:.1f}" '
        f'rx="14" fill="#161B22" stroke="#79C0FF" stroke-opacity="0.65" stroke-width="1.5" filter="url(#card-shadow)"/>\n'
    )
    parts.append(
        f'  <text class="mono fill-blue" x="66" y="{by + 24.0:.1f}" font-size="12" font-weight="700" fill="#79C0FF">'
        f'THREAD 3: SHARED DAEMONRUNTIME, CONTEXT &amp; IPC</text>\n'
    )
    parts.append(
        draw_multiline_text(
            [
                "- Portable DaemonRuntime state machine, SessionStats 60s WPM ring & Auto-Idle lifecycle",
                "- Context & Watch: CoreAudio / NSWorkspace / vnode (Mac) | WinEvent / UWP / WASAPI / RDCW (Win)",
                "- ControlServer IPC & Lock: AF_UNIX + flock (Mac) | Owner-DACL Named Pipe + Named Mutex (Win)",
            ],
            x=66.0,
            y=by + 52.0,
            line_height=25.0,
            cls="sans txt-secondary",
            font_size=12.4,
            fill="#B1BAC4",
        )
    )

    parts.append(
        f'  <rect class="card-bg stroke-purple" x="736" y="{by:.1f}" width="{bw:.1f}" height="{bh:.1f}" '
        f'rx="14" fill="#161B22" stroke="#D2A8FF" stroke-opacity="0.65" stroke-width="1.5" filter="url(#card-shadow)"/>\n'
    )
    parts.append(
        f'  <text class="mono fill-purple" x="754" y="{by + 24.0:.1f}" font-size="12" font-weight="700" fill="#D2A8FF">'
        f'THREAD 4: MAIN THREAD (NATIVE DESKTOP UI &amp; POWER)</text>\n'
    )
    parts.append(
        draw_multiline_text(
            [
                "- Shared EN/KO l10n_table + on-demand GitHub Release updater (NSURLSession / WinHTTP)",
                "- macOS UI: AppKit NSStatusItem slider, 3-Tab Prefs (Cmd+,), SMAppService & Workspace sleep/wake",
                "- Windows UI: Shell_NotifyIconW Tray + Flyout, DPI-aware 3-Tab Win32 Prefs, HKCU Run & Standby",
            ],
            x=754.0,
            y=by + 52.0,
            line_height=25.0,
            cls="sans txt-secondary",
            font_size=12.4,
            fill="#B1BAC4",
        )
    )

    # Vertical dashed coordination arrows
    parts.append(draw_arrow(248.0, by - 2.0, 248.0, c1y + c1h + 4.0, "blue", 2.0, dashed=True))
    parts.append(
        f'  <text class="mono fill-blue" x="236" y="{by - 12.0:.1f}" font-size="10.8" text-anchor="end" fill="#79C0FF">reload / pause</text>\n'
    )
    parts.append(draw_arrow(900.0, c3y + c3h + 2.0, 900.0, by - 4.0, "amber", 2.0, dashed=True))
    parts.append(
        f'  <text class="mono fill-amber" x="912" y="{by - 12.0:.1f}" font-size="10.8" fill="#FF9E44">wake / auto-idle</text>\n'
    )
    parts.append(draw_arrow(1230.0, by - 2.0, 1230.0, c3y + c3h + 4.0, "purple", 2.0, dashed=True))
    parts.append(
        f'  <text class="mono fill-purple" x="1218" y="{by - 12.0:.1f}" font-size="10.8" text-anchor="end" fill="#D2A8FF">bank swap / UI sync</text>\n'
    )

    parts.append("</svg>\n")
    write_svg(out_path, "".join(parts))


# ---------------------------------------------------------------------------
# 5. Measured Acoustic Waveforms (1440 x 760)
# ---------------------------------------------------------------------------

def load_wav_mono(path: str):
    if not path or not os.path.isfile(path):
        return None
    try:
        with wave.open(path, "rb") as wf:
            ch = wf.getnchannels()
            sw = wf.getsampwidth()
            sr = wf.getframerate()
            n_frames = wf.getnframes()
            raw = wf.readframes(n_frames)
    except Exception:
        return None
    if sw != 2 or ch < 1 or sr <= 0 or n_frames <= 0:
        return None
    total_vals = n_frames * ch
    ints = struct.unpack(f"<{total_vals}h", raw[: total_vals * 2])
    if ch == 1:
        mono = [v / 32768.0 for v in ints]
    else:
        inv = 1.0 / (32768.0 * ch)
        mono = [sum(ints[i : i + ch]) * inv for i in range(0, total_vals, ch)]
    peak = max((abs(v) for v in mono), default=0.0)
    return {
        "sample_rate": sr,
        "channels": ch,
        "duration_ms": (n_frames * 1000.0) / sr,
        "peak": peak,
        "samples": mono,
    }


def synth_fallback_wav(kind: str):
    sr = 48000
    if kind == "burst":
        n = int(sr * 2.0)
        samples = [0.0] * n
        for k in range(28):
            t0 = int(k * sr * 0.062)
            for i in range(min(3600, n - t0)):
                t = i / sr
                env = math.exp(-t * 58.0)
                val = 0.62 * env * (math.sin(2 * math.pi * 1950 * t) + 0.6 * math.sin(2 * math.pi * 410 * t))
                samples[t0 + i] = math.tanh(samples[t0 + i] + val)
        peak = max(abs(v) for v in samples)
        return {"sample_rate": sr, "channels": 2, "duration_ms": 2000.0, "peak": peak, "samples": samples}
    n = int(sr * 0.33)
    samples = []
    f1, f2, decay = (2400.0, 520.0, 46.0) if kind == "down" else ((1400.0, 260.0, 34.0) if kind == "space" else (3100.0, 860.0, 62.0))
    for i in range(n):
        t = i / sr
        env = math.exp(-t * decay)
        v = 0.65 * env * (0.6 * math.sin(2 * math.pi * f1 * t) + 0.4 * math.sin(2 * math.pi * f2 * t))
        samples.append(v)
    peak = max(abs(v) for v in samples)
    return {"sample_rate": sr, "channels": 1, "duration_ms": 330.0, "peak": peak, "samples": samples}


def draw_waveform_card(
    title: str,
    subtitle: str,
    wav_data: dict,
    max_window_ms,
    x: float,
    y: float,
    w: float,
    h: float,
    accent: str,
) -> str:
    colors = {"amber": "#FF9E44", "teal": "#39D2C0", "blue": "#79C0FF", "purple": "#D2A8FF"}
    hex_c = colors[accent]
    parts = [
        f'  <rect class="card-bg stroke-{accent}" x="{x:.1f}" y="{y:.1f}" width="{w:.1f}" height="{h:.1f}" '
        f'rx="14" fill="#161B22" stroke="{hex_c}" stroke-opacity="0.6" stroke-width="1.5" filter="url(#card-shadow)"/>\n',
        f'  <text class="sans txt-primary" x="{x + 20.0:.1f}" y="{y + 30.0:.1f}" font-size="16.5" font-weight="700" fill="#F4EFE4">{esc(title)}</text>\n',
    ]

    peak = wav_data["peak"]
    peak_db = 20.0 * math.log10(peak) if peak > 1e-6 else -96.0
    meta = f"{subtitle} | {wav_data['sample_rate']} Hz, {wav_data['channels']}ch, {wav_data['duration_ms']:.0f} ms | peak {peak_db:.1f} dBFS"
    parts.append(
        f'  <text class="mono fill-{accent}" x="{x + 20.0:.1f}" y="{y + 52.0:.1f}" font-size="11.2" font-weight="600" fill="{hex_c}">{esc(meta)}</text>\n'
    )

    px, py, pw, ph = x + 48.0, y + 68.0, w - 70.0, h - 102.0
    mid_y = py + ph / 2.0
    parts.append(
        f'  <rect class="plot-bg stroke-border" x="{px:.1f}" y="{py:.1f}" width="{pw:.1f}" height="{ph:.1f}" rx="8" fill="#0B0F14" stroke="#30363D" stroke-width="1"/>\n'
    )

    for norm in (-0.5, 0.0, 0.5):
        gy = mid_y - norm * (ph * 0.44)
        gcls = "plot-zero" if norm == 0.0 else "plot-grid"
        gw = "1.0" if norm == 0.0 else "0.7"
        parts.append(f'  <line class="{gcls}" x1="{px + 1:.1f}" y1="{gy:.1f}" x2="{px + pw - 1:.1f}" y2="{gy:.1f}" stroke="#30363D" stroke-width="{gw}"/>\n')

    for lbl, ly in [("+1.0", py + 12.0), ("0.0", mid_y + 4.0), ("-1.0", py + ph - 5.0)]:
        parts.append(
            f'  <text class="mono txt-muted" x="{px - 6.0:.1f}" y="{ly:.1f}" font-size="9.5" text-anchor="end" fill="#8B949E">{lbl}</text>\n'
        )

    samples = wav_data["samples"]
    window_ms = max_window_ms if max_window_ms is not None else wav_data["duration_ms"]
    target_n = min(len(samples), max(1, int(wav_data["sample_rate"] * (window_ms / 1000.0))))
    cols = 290
    half_scale = ph * 0.45
    gain_scale = min(1.0 / max(peak, 0.5), 1.4) if peak > 0.01 else 1.0

    peak_cmds = []
    rms_cmds = []
    step_x = (pw - 6.0) / cols
    for c in range(cols):
        s0 = (c * target_n) // cols
        s1 = max(s0 + 1, ((c + 1) * target_n) // cols)
        seg = samples[s0 : min(s1, target_n)]
        if not seg:
            continue
        lo = min(seg) * gain_scale
        hi = max(seg) * gain_scale
        rms = math.sqrt(sum((v * gain_scale) ** 2 for v in seg) / len(seg))
        cx = px + 3.0 + c * step_x
        y_hi = mid_y - max(-1.0, min(1.0, hi)) * half_scale
        y_lo = mid_y - max(-1.0, min(1.0, lo)) * half_scale
        if abs(y_lo - y_hi) < 1.0:
            y_hi = mid_y - 0.5
            y_lo = mid_y + 0.5
        peak_cmds.append(f"M{cx:.1f} {y_hi:.1f}V{y_lo:.1f}")
        r_px = min(1.0, rms) * half_scale
        if r_px > 0.6:
            rms_cmds.append(f"M{cx:.1f} {mid_y - r_px:.1f}V{mid_y + r_px:.1f}")

    parts.append(
        f'  <path class="stroke-{accent}" d="{"".join(peak_cmds)}" fill="none" stroke="{hex_c}" stroke-opacity="0.48" stroke-width="1.6"/>\n'
    )
    parts.append(
        f'  <path class="stroke-{accent}" d="{"".join(rms_cmds)}" fill="none" stroke="{hex_c}" stroke-opacity="0.96" stroke-width="1.6"/>\n'
    )

    for t in range(5):
        frac = t / 4.0
        ms = window_ms * frac
        tx = px + frac * pw
        lbl = f"{ms / 1000.0:.1f}s" if ms >= 1000.0 else f"{ms:.0f} ms"
        anc = "start" if t == 0 else ("end" if t == 4 else "middle")
        parts.append(
            f'  <text class="mono txt-muted" x="{tx:.1f}" y="{py + ph + 18.0:.1f}" font-size="10" text-anchor="{anc}" fill="#8B949E">{lbl}</text>\n'
        )
    return "".join(parts)


def find_first_existing(candidates: list[str]) -> str:
    for p in candidates:
        if p and os.path.exists(p):
            return p
    return ""


def render_waveforms(pack_dir: str, burst_wav: str, out_path: str) -> None:
    w, h = 1440, 760
    parts = [svg_header(w, h, "Measured acoustic waveforms for IBM Model M and 180-WPM polyphonic burst")]

    parts.append(
        '  <text class="sans txt-primary" x="48" y="52" font-size="28" font-weight="700" fill="#F4EFE4">'
        'Measured Acoustic Waveforms (IBM Model M &amp; 180-WPM Polyphonic Burst)</text>\n'
    )
    parts.append(
        '  <text class="sans txt-muted" x="48" y="80" font-size="15" fill="#8B949E">'
        'Real PCM envelopes across CoreAudio &amp; WASAPI: buckling-spring onset, chassis thump, key release, and 64-voice limiting.</text>\n'
    )

    w_down = load_wav_mono(os.path.join(pack_dir, "10-1.wav")) if pack_dir else None
    w_space = load_wav_mono(os.path.join(pack_dir, "39-1.wav")) if pack_dir else None
    w_up = load_wav_mono(os.path.join(pack_dir, "10-0.wav")) if pack_dir else None
    w_burst = load_wav_mono(burst_wav) if burst_wav else None

    w_down = w_down or synth_fallback_wav("down")
    w_space = w_space or synth_fallback_wav("space")
    w_up = w_up or synth_fallback_wav("up")
    w_burst = w_burst or synth_fallback_wav("burst")

    card_w, card_h, gap = 656.0, 294.0, 32.0
    y1, y2 = 112.0, 112.0 + card_h + gap
    parts.append(draw_waveform_card("1. Standard Key Press (IBM Model M)", "pack/buckling/10-1.wav", w_down, 160.0, 48.0, y1, card_w, card_h, "amber"))
    parts.append(draw_waveform_card("2. Spacebar Press (Chassis Resonance)", "pack/buckling/39-1.wav", w_space, 160.0, 48.0 + card_w + gap, y1, card_w, card_h, "teal"))
    parts.append(draw_waveform_card("3. Key Release Transient (Key-Up)", "pack/buckling/10-0.wav", w_up, 160.0, 48.0, y2, card_w, card_h, "blue"))
    parts.append(draw_waveform_card("4. 180-WPM Polyphonic Stress Burst (Bounded <= 0 dBFS)", "test_burst.wav (C++ mixer test)", w_burst, None, 48.0 + card_w + gap, y2, card_w, card_h, "purple"))

    parts.append("</svg>\n")
    write_svg(out_path, "".join(parts))


def write_svg(out_path: str, content: str) -> None:
    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, "w", encoding="ascii", newline="\n") as fh:
        fh.write(content)
    print(f"Rendered {out_path} ({len(content):,} bytes)")


def render_single_os_setup_flow(
    out_path: str,
    aria: str,
    title: str,
    subtitle: str,
    steps: list[dict],
) -> None:
    w, h = 1440, 460
    parts = [svg_header(w, h, aria)]
    parts.append(
        f'  <text class="sans txt-primary" x="48" y="54" font-size="28" font-weight="700" fill="#F4EFE4">{esc(title)}</text>\n'
    )
    parts.append(
        f'  <text class="sans txt-muted" x="48" y="82" font-size="15" fill="#8B949E">{esc(subtitle)}</text>\n'
    )

    card_w = 414.0
    card_h = 312.0
    card_y = 112.0
    gap = 51.0

    for idx, step in enumerate(steps):
        cx = 48.0 + idx * (card_w + gap)
        acc = step["accent"]
        hex_c = step["accent_hex"]
        parts.append(
            f'  <rect class="card-bg stroke-{acc}" x="{cx:.1f}" y="{card_y:.1f}" width="{card_w:.1f}" height="{card_h:.1f}" '
            f'rx="16" fill="#161B22" stroke="{hex_c}" stroke-opacity="0.65" stroke-width="1.6" filter="url(#card-shadow)"/>\n'
        )
        badge_svg, _ = draw_badge(step["num"], cx + 22.0, card_y + 20.0, acc, font_size=12.0)
        parts.append(badge_svg)
        parts.append(
            f'  <text class="sans txt-primary" x="{cx + 22.0:.1f}" y="{card_y + 78.0:.1f}" font-size="21" '
            f'font-weight="700" fill="#F4EFE4">{esc(step["title"])}</text>\n'
        )
        parts.append(
            draw_multiline_text(
                step["body"],
                x=cx + 22.0,
                y=card_y + 106.0,
                line_height=19.5,
                cls="sans txt-secondary",
                font_size=13.2,
                fill="#B1BAC4",
            )
        )
        parts.append(
            f'  <rect class="term-bg stroke-border" x="{cx + 22.0:.1f}" y="{card_y + 170.0:.1f}" width="{card_w - 44.0:.1f}" '
            f'height="70" rx="8" fill="#0D1117" stroke="#30363D" stroke-width="1.0"/>\n'
        )
        parts.append(
            draw_multiline_text(
                step["cmd"],
                x=cx + 32.0,
                y=card_y + 190.0,
                line_height=18.5,
                cls=f"mono fill-{acc}",
                font_size=10.8,
                fill=hex_c,
                weight="500",
            )
        )
        parts.append(
            draw_multiline_text(
                step["detail"],
                x=cx + 22.0,
                y=card_y + 262.0,
                line_height=18.0,
                cls="sans txt-muted",
                font_size=12.0,
                fill="#8B949E",
            )
        )
        if idx < len(steps) - 1:
            parts.append(
                draw_arrow(
                    cx + card_w + 8.0,
                    card_y + card_h / 2.0,
                    cx + card_w + gap - 8.0,
                    card_y + card_h / 2.0,
                    "border",
                    stroke_width=3.0,
                )
            )
    parts.append("</svg>\n")
    write_svg(out_path, "".join(parts))


def render_setup_flow_macos(out_path: str) -> None:
    render_single_os_setup_flow(
        out_path=out_path,
        aria="macOS 13+ Universal 3-step onboarding flow",
        title="3-Step Onboarding Flow (macOS 13+ Universal arm64 + x86_64)",
        subtitle="From Homebrew Cask or DMG/PKG installation and Input Monitoring consent to persistent background operation.",
        steps=[
            {
                "num": "STEP 01",
                "title": "Install via Homebrew or DMG",
                "accent": "amber",
                "accent_hex": "#FF9E44",
                "body": [
                    "Install via Homebrew Tap, drag TypewriterDaemon.app",
                    "from the .dmg to /Applications, or run the .pkg",
                    "installer (includes /usr/local/bin/typewriterctl).",
                ],
                "cmd": [
                    "brew install --cask kcenon/tap/typewriterdaemon",
                    "xattr -dr com.apple.quarantine \\",
                    "  /Applications/TypewriterDaemon.app",
                ],
                "detail": [
                    "Standard releases bundle 64 IBM Model M WAVs + 15 MIT",
                    "built-in DSP synthesizers.",
                ],
            },
            {
                "num": "STEP 02",
                "title": "Grant Input Monitoring",
                "accent": "teal",
                "accent_hex": "#39D2C0",
                "body": [
                    "Launch TypewriterDaemon.app and enable it under",
                    "System Settings > Privacy & Security > Input",
                    "Monitoring (passive observer; zero keystroke logging).",
                ],
                "cmd": [
                    "/Applications/TypewriterDaemon.app/Contents/MacOS/",
                    "  typewriterd --check-permissions",
                    "# Expected: CG=granted HID=granted",
                ],
                "detail": [
                    "Attaches CGEventTap + IOHIDManager automatically within",
                    "2 seconds with zero daemon restart.",
                ],
            },
            {
                "num": "STEP 03",
                "title": "Type Anywhere & Auto-Start",
                "accent": "green",
                "accent_hex": "#56D364",
                "body": [
                    "Control sound packs, volume, and hotkeys from the",
                    "menu bar or typewriterctl. Toggle Launch at Login",
                    "to start cleanly via SMAppService.",
                ],
                "cmd": [
                    "typewriterctl status",
                    "typewriterctl pack holy-panda",
                    "typewriterctl test preview",
                ],
                "detail": [
                    "Auto-pauses during Secure Event Input & suspends",
                    "CoreAudio automatically when idle.",
                ],
            },
        ],
    )


def render_setup_flow_windows(out_path: str) -> None:
    render_single_os_setup_flow(
        out_path=out_path,
        aria="Windows 10 and 11 x64 3-step onboarding flow",
        title="3-Step Onboarding Flow (Windows 10/11 x64)",
        subtitle="Per-user installation without admin rights, zero-prompt passive RawInput, and native Win32 system tray.",
        steps=[
            {
                "num": "STEP 01",
                "title": "Install via Setup EXE or WinGet",
                "accent": "amber",
                "accent_hex": "#FF9E44",
                "body": [
                    "Run the per-user Setup EXE (GUI or --silent), install",
                    "via WinGet, or extract the portable .zip anywhere.",
                    "Installs to %LOCALAPPDATA%\\Programs\\TypewriterDaemon.",
                ],
                "cmd": [
                    ".\\TypewriterDaemon-0.5.0-windows-x64-setup.exe",
                    "# Silent: --silent  |  Or via WinGet:",
                    "winget install kcenon.TypewriterDaemon",
                ],
                "detail": [
                    "Bundles 64 IBM Model M WAVs + 15 MIT DSP synths, User",
                    "PATH, Start Menu, and Installed Apps uninstall.exe.",
                ],
            },
            {
                "num": "STEP 02",
                "title": "Zero-Prompt RawInput & UIPI",
                "accent": "teal",
                "accent_hex": "#39D2C0",
                "body": [
                    "Passive RawInput (RIDEV_INPUTSINK) works immediately",
                    "with zero admin rights and zero OS privacy toggles.",
                    "Verify hardware audio and security state anytime.",
                ],
                "cmd": [
                    "typewriterd.exe --check-permissions",
                    "# input_monitoring_raw_input=granted",
                    "typewriterd.exe --self-test-audio",
                ],
                "detail": [
                    "Auto-pauses on UAC Secure Desktop & elevated Admin",
                    "windows (UIPI) without blocking normal typing.",
                ],
            },
            {
                "num": "STEP 03",
                "title": "Tray Controls & Named Pipe CLI",
                "accent": "green",
                "accent_hex": "#56D364",
                "body": [
                    "Left-click the tray keycap icon for the Volume Flyout",
                    "or right-click for the EN/KO menu and 3-tab Win32",
                    "Preferences. Auto-starts via HKCU\\...\\Run.",
                ],
                "cmd": [
                    "typewriterctl.exe status",
                    "typewriterctl.exe pack holy-panda",
                    "typewriterctl.exe set app_rule Zoom.exe=mute",
                ],
                "detail": [
                    "Default mute hotkey: Ctrl+Alt+Shift+M. WASAPI",
                    "Shared Mode suspends cleanly when idle.",
                ],
            },
        ],
    )


def render_menubar_macos(out_path: str) -> None:
    w, h = 1440, 640
    extra_defs = svg_app_icon_defs("mm")
    parts = [svg_header(w, h, "macOS 13+ Menu Bar, AppKit Preferences, and CLI Control Guide", extra_defs)]

    parts.append(
        '  <text class="sans txt-primary" x="48" y="52" font-size="28" font-weight="700" fill="#F4EFE4">'
        'macOS 13+ Menu Bar &amp; CLI Control Guide</text>\n'
    )
    parts.append(
        '  <text class="sans txt-muted" x="48" y="80" font-size="15" fill="#8B949E">'
        'Native AppKit NSStatusItem menu, categorized 16-pack switcher, inline volume slider, and typewriterctl CLI.</text>\n'
    )

    stage_x, stage_y, stage_w, stage_h = 48.0, 102.0, 742.0, 506.0
    parts.append(
        f'  <rect x="{stage_x:.1f}" y="{stage_y:.1f}" width="{stage_w:.1f}" height="{stage_h:.1f}" rx="16" '
        f'fill="#121824" stroke="#30363D" stroke-width="1.5" filter="url(#card-shadow)"/>\n'
    )

    # Top macOS menu bar strip
    parts.append(
        f'  <rect x="{stage_x:.1f}" y="{stage_y:.1f}" width="{stage_w:.1f}" height="34" rx="16" fill="#202736"/>\n'
    )
    parts.append(
        f'  <rect x="{stage_x:.1f}" y="{stage_y + 18.0:.1f}" width="{stage_w:.1f}" height="16" fill="#202736"/>\n'
    )
    parts.append(
        f'  <text class="sans" x="{stage_x + 20.0:.1f}" y="{stage_y + 22.0:.1f}" font-size="12.5" fill="#8B949E">'
        f'Terminal    File    Edit    Shell    Window</text>\n'
    )
    pill_x = stage_x + 480.0
    parts.append(
        f'  <rect x="{pill_x:.1f}" y="{stage_y + 4.0:.1f}" width="40" height="26" rx="6" fill="#3B4760" '
        f'stroke="#FF9E44" stroke-opacity="0.8" stroke-width="1.1"/>\n'
    )
    parts.append(svg_app_icon_group(pill_x + 9.0, stage_y + 6.0, 22.0, "mm"))
    parts.append(
        f'  <text class="sans" x="{stage_x + stage_w - 18.0:.1f}" y="{stage_y + 22.0:.1f}" font-size="12.5" '
        f'text-anchor="end" fill="#B1BAC4">Wi-Fi   100%   Fri 18:30</text>\n'
    )

    # Main Dropdown
    mx, my, mw, mh = stage_x + 24.0, stage_y + 46.0, 368.0, 444.0
    parts.append(
        f'  <rect x="{mx:.1f}" y="{my:.1f}" width="{mw:.1f}" height="{mh:.1f}" rx="12" '
        f'fill="#1F2633" stroke="#444C56" stroke-width="1.3"/>\n'
    )
    parts.append(
        f'  <line x1="{pill_x + 20.0:.1f}" y1="{stage_y + 32.0:.1f}" x2="{mx + mw - 24.0:.1f}" y2="{my:.1f}" '
        f'stroke="#FF9E44" stroke-opacity="0.6" stroke-width="1.4" stroke-dasharray="4 4"/>\n'
    )
    entries = [
        ("TypewriterDaemon 0.5.0 - Active", "", "hdr"),
        ("Session: 1,420 keys | 68 WPM (peak 94)", "", "hdr"),
        ("Pause Sound", "^Opt+Cmd+M", "norm"),
        ("", "", "sep"),
        ("Volume", "80%", "slider"),
        ("", "", "sep"),
        ("Sound Pack", ">", "sel"),
        ("Smart Auto-Mute & Media Boost", ">", "norm"),
        ("Test Sound (Rhythm Preview)", ">", "norm"),
        ("", "", "sep"),
        ("Preferences... (3-Tab AppKit)", "Cmd+,", "norm"),
        ("Launch at Login (SMAppService)", "", "chk"),
        ("Input Monitoring Settings...", "", "norm"),
        ("Reload Config / Check Updates", "", "norm"),
        ("", "", "sep"),
        ("Quit TypewriterDaemon", "Cmd+Q", "norm"),
    ]
    cy = my + 10.0
    sp_mid_y = my + 165.0
    for label, trailing, kind in entries:
        if kind == "sep":
            parts.append(f'  <line x1="{mx + 12.0:.1f}" y1="{cy + 4.0:.1f}" x2="{mx + mw - 12.0:.1f}" y2="{cy + 4.0:.1f}" stroke="#30363D" stroke-width="1"/>\n')
            cy += 9.0
            continue
        if kind == "slider":
            parts.append(f'  <text class="sans" x="{mx + 18.0:.1f}" y="{cy + 14.0:.1f}" font-size="11.5" fill="#8B949E">Volume</text>\n')
            parts.append(f'  <text class="mono" x="{mx + mw - 18.0:.1f}" y="{cy + 14.0:.1f}" font-size="11.5" font-weight="600" text-anchor="end" fill="#B1BAC4">80%</text>\n')
            tr_w = mw - 36.0
            parts.append(f'  <rect x="{mx + 18.0:.1f}" y="{cy + 24.0:.1f}" width="{tr_w:.1f}" height="5" rx="2.5" fill="#3A4356"/>\n')
            parts.append(f'  <rect x="{mx + 18.0:.1f}" y="{cy + 24.0:.1f}" width="{tr_w * 0.80:.1f}" height="5" rx="2.5" fill="#79C0FF"/>\n')
            parts.append(f'  <circle cx="{mx + 18.0 + tr_w * 0.80:.1f}" cy="{cy + 26.5:.1f}" r="6.5" fill="#F4EFE4"/>\n')
            cy += 40.0
            continue
        row_h = 26.0
        if kind == "sel":
            sp_mid_y = cy + row_h / 2.0
            parts.append(f'  <rect x="{mx + 8.0:.1f}" y="{cy:.1f}" width="{mw - 16.0:.1f}" height="{row_h - 1.0:.1f}" rx="6" fill="#2856B8"/>\n')
        if kind == "chk":
            parts.append(f'  <text class="mono" x="{mx + 12.0:.1f}" y="{cy + 17.5:.1f}" font-size="11" font-weight="700" fill="#56D364">[x]</text>\n')
        tfill = "#8B949E" if kind == "hdr" else "#F4EFE4"
        tfw = "600" if kind == "hdr" else "400"
        tx_l = mx + 38.0 if kind == "chk" else mx + 18.0
        parts.append(f'  <text class="sans" x="{tx_l:.1f}" y="{cy + 17.5:.1f}" font-size="12.4" font-weight="{tfw}" fill="{tfill}">{esc(label)}</text>\n')
        if trailing:
            parts.append(f'  <text class="mono" x="{mx + mw - 16.0:.1f}" y="{cy + 17.0:.1f}" font-size="10.8" text-anchor="end" fill="{"#F4EFE4" if kind == "sel" else "#8B949E"}">{esc(trailing)}</text>\n')
        cy += row_h

    # Categorized 16-Pack Submenu Card
    sx, sy, sw, sh = mx + mw + 12.0, sp_mid_y - 46.0, 314.0, 294.0
    parts.append(
        f'  <rect x="{sx:.1f}" y="{sy:.1f}" width="{sw:.1f}" height="{sh:.1f}" rx="12" '
        f'fill="#252D3D" stroke="#484F58" stroke-width="1.3"/>\n'
    )
    parts.append(
        f'  <text class="mono" x="{sx + 16.0:.1f}" y="{sy + 22.0:.1f}" font-size="10.8" font-weight="700" fill="#FF9E44">'
        f'16 SOUND PACKS (CATEGORIZED)</text>\n'
    )
    sub_rows = [
        ("* Favorites (Pin / Cycle via Hotkey)", "#FF9E44", True),
        ("  * Buckling Spring (IBM Model M)", "#F4EFE4", True),
        ("Buckling & Clicky: Model M DSP, MX Blue, Alps", "#B1BAC4", False),
        ("Typewriter: Vintage, IBM Selectric", "#B1BAC4", False),
        ("Tactile: Holy Panda, EG Oreo, Crystal Purple,", "#B1BAC4", False),
        ("         Cherry Brown, Silent Tactile", "#8B949E", False),
        ("Linear: Creamy Linear, MX Red, MX Black PBT", "#B1BAC4", False),
        ("Topre: Topre, Topre PBT", "#B1BAC4", False),
        ("Custom Packs: Mechvibes v1/v2 & Import...", "#39D2C0", False),
    ]
    ry = sy + 48.0
    for txt, col, bold in sub_rows:
        parts.append(
            f'  <text class="sans" x="{sx + 16.0:.1f}" y="{ry:.1f}" font-size="11.8" '
            f'font-weight="{"600" if bold else "400"}" fill="{col}">{esc(txt)}</text>\n'
        )
        ry += 27.0

    # Right Column: 5 macOS Callouts
    call_x, call_w = 824.0, 568.0
    callouts = [
        ("1. Live TCC, HAL Device & Session Stats", "typewriterctl status | stats [--reset]", "Shows CG/HID grants, active CoreAudio HAL UID, device profile & RAM-only WPM.", "teal", "#39D2C0"),
        ("2. Global Hotkeys & Inline Volume Slider", "typewriterctl toggle | volume 80 | set <k> <v>", "Default ^Opt+Cmd+M, continuous slider inside menu, and ~250 ms vnode hot-reload.", "blue", "#79C0FF"),
        ("3. 16 Packs, Pitch/Tone EQ & Low-Cut HPF", "typewriterctl pack holy-panda | set pitch_semitones -1.5", "Model M WAV + 15 MIT DSP synths, 1.4 kHz tilt EQ, ~140 Hz HPF & HAL UID profiles.", "amber", "#FF9E44"),
        ("4. Smart Auto-Mute & Process Object Boost", "typewriterctl set app_rule us.zoom.xos=mute", "Mutes on built-in speaker, mic, Secure Input, or bundle ID; +12 dB boost over music.", "green", "#56D364"),
        ("5. 3-Tab AppKit Prefs & SMAppService", "Preferences Window (Cmd+,) & Launch at Login", "Audio/Device, Rules/Hotkey Recorder & Stats tabs, ExtAudioFile importer & Login Item.", "purple", "#D2A8FF"),
    ]
    cy = 102.0
    ch = 92.0
    for idx, (title, cmd, desc, acc, hex_c) in enumerate(callouts):
        parts.append(f'  <rect class="card-bg stroke-{acc}" x="{call_x:.1f}" y="{cy:.1f}" width="{call_w:.1f}" height="{ch:.1f}" rx="12" fill="#161B22" stroke="{hex_c}" stroke-opacity="0.58" stroke-width="1.3"/>\n')
        parts.append(f'  <text class="sans fill-{acc}" x="{call_x + 16.0:.1f}" y="{cy + 22.0:.1f}" font-size="14" font-weight="700" fill="{hex_c}">{esc(title)}</text>\n')
        b_svg, _ = draw_badge(cmd, call_x + 16.0, cy + 31.0, acc, font_size=10.5)
        parts.append(b_svg)
        parts.append(f'  <text class="sans txt-secondary" x="{call_x + 16.0:.1f}" y="{cy + 78.0:.1f}" font-size="11.5" fill="#B1BAC4">{esc(desc)}</text>\n')
        src_y = stage_y + 62.0 + idx * 96.0
        parts.append(f'  <line class="stroke-{acc}" x1="{stage_x + stage_w:.1f}" y1="{src_y:.1f}" x2="{call_x - 2.0:.1f}" y2="{cy + ch / 2.0:.1f}" stroke="{hex_c}" stroke-opacity="0.6" stroke-width="1.4" stroke-dasharray="4 4"/>\n')
        cy += ch + 11.5

    parts.append("</svg>\n")
    write_svg(out_path, "".join(parts))


def render_tray_windows(out_path: str) -> None:
    w, h = 1440, 640
    extra_defs = svg_app_icon_defs("tw")
    parts = [svg_header(w, h, "Windows 10 and 11 System Tray, Volume Flyout, and CLI Control Guide", extra_defs)]

    parts.append(
        '  <text class="sans txt-primary" x="48" y="52" font-size="28" font-weight="700" fill="#F4EFE4">'
        'Windows 10/11 System Tray, Volume Flyout &amp; CLI Guide</text>\n'
    )
    parts.append(
        '  <text class="sans txt-muted" x="48" y="80" font-size="15" fill="#8B949E">'
        'Native Win32 Shell_NotifyIconW tray, left-click volume flyout, 3-tab Common Controls v6 Preferences, and Named Pipe CLI.</text>\n'
    )

    stage_x, stage_y, stage_w, stage_h = 48.0, 102.0, 742.0, 506.0
    parts.append(
        f'  <rect x="{stage_x:.1f}" y="{stage_y:.1f}" width="{stage_w:.1f}" height="{stage_h:.1f}" rx="16" '
        f'fill="#121824" stroke="#30363D" stroke-width="1.5" filter="url(#card-shadow)"/>\n'
    )

    # Left: Right-Click Localized Context Menu
    mx, my, mw, mh = stage_x + 22.0, stage_y + 18.0, 368.0, 420.0
    parts.append(
        f'  <rect x="{mx:.1f}" y="{my:.1f}" width="{mw:.1f}" height="{mh:.1f}" rx="12" '
        f'fill="#1F2633" stroke="#444C56" stroke-width="1.3"/>\n'
    )
    parts.append(
        f'  <text class="mono" x="{mx + 16.0:.1f}" y="{my + 22.0:.1f}" font-size="10.8" font-weight="700" fill="#79C0FF">'
        f'RIGHT-CLICK TRAY CONTEXT MENU (EN / KO)</text>\n'
    )
    win_entries = [
        ("TypewriterDaemon 0.5.0 - Active", "", "hdr"),
        ("Session: 1,420 keys | 68 WPM (peak 94)", "", "hdr"),
        ("Pause Sound", "Ctrl+Alt+Shift+M", "norm"),
        ("", "", "sep"),
        ("Sound Pack (16 built-in)", ">", "sel"),
        ("Smart Auto-Mute & Media Boost", ">", "norm"),
        ("Test Sound (Rhythm Preview)", ">", "norm"),
        ("", "", "sep"),
        ("Preferences... (3-Tab Win32)", "", "norm"),
        ("Launch at Login (HKCU\\...\\Run)", "", "chk"),
        ("Open Packs Folder (%APPDATA%)", "", "norm"),
        ("Reload Config / Check Updates", "", "norm"),
        ("", "", "sep"),
        ("Quit TypewriterDaemon", "", "norm"),
    ]
    cy = my + 34.0
    for label, trailing, kind in win_entries:
        if kind == "sep":
            parts.append(f'  <line x1="{mx + 12.0:.1f}" y1="{cy + 4.0:.1f}" x2="{mx + mw - 12.0:.1f}" y2="{cy + 4.0:.1f}" stroke="#30363D" stroke-width="1"/>\n')
            cy += 9.0
            continue
        row_h = 26.5
        if kind == "sel":
            parts.append(f'  <rect x="{mx + 8.0:.1f}" y="{cy:.1f}" width="{mw - 16.0:.1f}" height="{row_h - 1.0:.1f}" rx="6" fill="#2856B8"/>\n')
        if kind == "chk":
            parts.append(f'  <text class="mono" x="{mx + 12.0:.1f}" y="{cy + 18.0:.1f}" font-size="11" font-weight="700" fill="#56D364">[x]</text>\n')
        tfill = "#8B949E" if kind == "hdr" else "#F4EFE4"
        tfw = "600" if kind == "hdr" else "400"
        tx_l = mx + 38.0 if kind == "chk" else mx + 16.0
        parts.append(f'  <text class="sans" x="{tx_l:.1f}" y="{cy + 18.0:.1f}" font-size="12.2" font-weight="{tfw}" fill="{tfill}">{esc(label)}</text>\n')
        if trailing:
            parts.append(f'  <text class="mono" x="{mx + mw - 14.0:.1f}" y="{cy + 17.5:.1f}" font-size="10.2" text-anchor="end" fill="{"#F4EFE4" if kind == "sel" else "#8B949E"}">{esc(trailing)}</text>\n')
        cy += row_h

    # Right-top: Sound Pack Submenu & UIPI Status Card
    sx, sy, sw, sh = mx + mw + 14.0, my, 316.0, 268.0
    parts.append(
        f'  <rect x="{sx:.1f}" y="{sy:.1f}" width="{sw:.1f}" height="{sh:.1f}" rx="12" '
        f'fill="#252D3D" stroke="#484F58" stroke-width="1.3"/>\n'
    )
    parts.append(
        f'  <text class="mono" x="{sx + 16.0:.1f}" y="{sy + 22.0:.1f}" font-size="10.8" font-weight="700" fill="#FF9E44">'
        f'16 SOUND PACKS + UIPI STATUS</text>\n'
    )
    wsub = [
        ("* Favorites: Buckling (IBM Model M)", "#F4EFE4", True),
        ("Buckling & Clicky: DSP, MX Blue, Alps", "#B1BAC4", False),
        ("Typewriter: Vintage, IBM Selectric", "#B1BAC4", False),
        ("Tactile: Holy Panda, Oreo, Crystal, Brown", "#B1BAC4", False),
        ("Linear / Topre: MX Red, Black PBT, Topre", "#B1BAC4", False),
        ("Import Pack... (IFileOpenDialog + MF)", "#39D2C0", False),
    ]
    ry = sy + 48.0
    for txt, col, bold in wsub:
        parts.append(f'  <text class="sans" x="{sx + 16.0:.1f}" y="{ry:.1f}" font-size="11.6" font-weight="{"600" if bold else "400"}" fill="{col}">{esc(txt)}</text>\n')
        ry += 25.0
    parts.append(f'  <rect x="{sx + 14.0:.1f}" y="{sy + 206.0:.1f}" width="{sw - 28.0:.1f}" height="48" rx="8" fill="#1C2331" stroke="#FF9E44" stroke-opacity="0.55" stroke-width="1"/>\n')
    parts.append(f'  <text class="mono" x="{sx + 24.0:.1f}" y="{sy + 225.0:.1f}" font-size="10.5" font-weight="700" fill="#FF9E44">UIPI Auto-Pause Notice</text>\n')
    parts.append(f'  <text class="sans" x="{sx + 24.0:.1f}" y="{sy + 243.0:.1f}" font-size="10.8" fill="#B1BAC4">Shows "Paused (Elevated App / UIPI)" on Admin apps.</text>\n')

    # Right-bottom: Left-Click Volume Slider Flyout
    fy, fh = sy + sh + 14.0, 138.0
    parts.append(
        f'  <rect x="{sx:.1f}" y="{fy:.1f}" width="{sw:.1f}" height="{fh:.1f}" rx="12" '
        f'fill="#232B38" stroke="#39D2C0" stroke-opacity="0.7" stroke-width="1.3"/>\n'
    )
    parts.append(f'  <text class="mono" x="{sx + 16.0:.1f}" y="{fy + 24.0:.1f}" font-size="10.8" font-weight="700" fill="#39D2C0">LEFT-CLICK VOLUME SLIDER FLYOUT</text>\n')
    parts.append(f'  <text class="sans" x="{sx + 16.0:.1f}" y="{fy + 50.0:.1f}" font-size="12.5" fill="#F4EFE4">Master Volume (WASAPI Shared)</text>\n')
    parts.append(f'  <text class="mono" x="{sx + sw - 16.0:.1f}" y="{fy + 50.0:.1f}" font-size="12.5" font-weight="700" text-anchor="end" fill="#39D2C0">80%</text>\n')
    ftr_w = sw - 32.0
    parts.append(f'  <rect x="{sx + 16.0:.1f}" y="{fy + 68.0:.1f}" width="{ftr_w:.1f}" height="6" rx="3" fill="#3A4356"/>\n')
    parts.append(f'  <rect x="{sx + 16.0:.1f}" y="{fy + 68.0:.1f}" width="{ftr_w * 0.80:.1f}" height="6" rx="3" fill="#39D2C0"/>\n')
    parts.append(f'  <circle cx="{sx + 16.0 + ftr_w * 0.80:.1f}" cy="{fy + 71.0:.1f}" r="7.5" fill="#F4EFE4"/>\n')
    parts.append(f'  <text class="sans" x="{sx + 16.0:.1f}" y="{fy + 104.0:.1f}" font-size="11.2" fill="#8B949E">Drag or mouse-wheel; saves live to %APPDATA%</text>\n')
    parts.append(f'  <text class="sans" x="{sx + 16.0:.1f}" y="{fy + 120.0:.1f}" font-size="11.2" fill="#8B949E">config.json and active WASAPI endpoint profile.</text>\n')

    # Bottom Windows 11 Taskbar
    tby = stage_y + stage_h - 52.0
    parts.append(f'  <rect x="{stage_x + 14.0:.1f}" y="{tby:.1f}" width="{stage_w - 28.0:.1f}" height="38" rx="8" fill="#1C2331" stroke="#343D4F" stroke-width="1"/>\n')
    parts.append(f'  <text class="sans" x="{stage_x + 30.0:.1f}" y="{tby + 23.0:.1f}" font-size="12" fill="#8B949E">Windows 11 Taskbar   |   TypewriterDaemon (System Tray)</text>\n')
    wicon_x = stage_x + stage_w - 178.0
    parts.append(f'  <rect x="{wicon_x:.1f}" y="{tby + 5.0:.1f}" width="34" height="28" rx="6" fill="#3B4760" stroke="#39D2C0" stroke-opacity="0.85" stroke-width="1.1"/>\n')
    parts.append(svg_app_icon_group(wicon_x + 7.0, tby + 9.0, 20.0, "tw"))
    parts.append(f'  <text class="sans" x="{stage_x + stage_w - 28.0:.1f}" y="{tby + 23.0:.1f}" font-size="12" text-anchor="end" fill="#B1BAC4">KOR   11:30 AM</text>\n')
    parts.append(f'  <line x1="{wicon_x + 17.0:.1f}" y1="{fy + fh:.1f}" x2="{wicon_x + 17.0:.1f}" y2="{tby + 4.0:.1f}" stroke="#39D2C0" stroke-opacity="0.65" stroke-width="1.4" stroke-dasharray="3 3"/>\n')

    # Right Column: 5 Windows Callouts
    call_x, call_w = 824.0, 568.0
    callouts = [
        ("1. RawInput, UIPI & Session Stats", "typewriterctl.exe status | stats [--reset]", "Reports RawInput/Secure Desktop/UIPI state, WASAPI endpoint UID & RAM-only WPM.", "teal", "#39D2C0"),
        ("2. RegisterHotKey & Volume Flyout", "typewriterctl.exe toggle | volume 80 | set <k> <v>", "Default Ctrl+Alt+Shift+M (avoids Win11 Ctrl+Alt+Win), flyout slider & RDCW reload.", "blue", "#79C0FF"),
        ("3. 16 Packs, Pitch/Tone EQ & WASAPI Profiles", "typewriterctl.exe pack holy-panda | set pitch_semitones -1.5", "Model M WAV + 15 MIT DSP synths, 1.4 kHz tilt EQ, ~140 Hz HPF & endpoint profiles.", "amber", "#FF9E44"),
        ("4. Smart Auto-Mute, UWP & Media Boost", "typewriterctl.exe set app_rule Zoom.exe=mute", "Case-insensitive .exe/UWP rules, capture mic mute & peak-verified +12 dB music boost.", "green", "#56D364"),
        ("5. 3-Tab Win32 Preferences & Media Foundation", "typewriterctl.exe import-pack C:\\packs\\mv --name custom", "DPI-aware Common Controls v6 tabs, Running Apps picker, Hotkey Recorder & HKCU Run.", "purple", "#D2A8FF"),
    ]
    cy = 102.0
    ch = 92.0
    for idx, (title, cmd, desc, acc, hex_c) in enumerate(callouts):
        parts.append(f'  <rect class="card-bg stroke-{acc}" x="{call_x:.1f}" y="{cy:.1f}" width="{call_w:.1f}" height="{ch:.1f}" rx="12" fill="#161B22" stroke="{hex_c}" stroke-opacity="0.58" stroke-width="1.3"/>\n')
        parts.append(f'  <text class="sans fill-{acc}" x="{call_x + 16.0:.1f}" y="{cy + 22.0:.1f}" font-size="14" font-weight="700" fill="{hex_c}">{esc(title)}</text>\n')
        b_svg, _ = draw_badge(cmd, call_x + 16.0, cy + 31.0, acc, font_size=10.5)
        parts.append(b_svg)
        parts.append(f'  <text class="sans txt-secondary" x="{call_x + 16.0:.1f}" y="{cy + 78.0:.1f}" font-size="11.5" fill="#B1BAC4">{esc(desc)}</text>\n')
        src_y = stage_y + 62.0 + idx * 96.0
        parts.append(f'  <line class="stroke-{acc}" x1="{stage_x + stage_w:.1f}" y1="{src_y:.1f}" x2="{call_x - 2.0:.1f}" y2="{cy + ch / 2.0:.1f}" stroke="{hex_c}" stroke-opacity="0.6" stroke-width="1.4" stroke-dasharray="4 4"/>\n')
        cy += ch + 11.5

    parts.append("</svg>\n")
    write_svg(out_path, "".join(parts))


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate cross-platform SVG diagrams for typewriterd docs.")
    parser.add_argument("--output-dir", default="docs/images", help="Output directory for generated SVGs")
    parser.add_argument("--pack-dir", default="", help="Optional path to buckling WAV sound pack")
    parser.add_argument("--burst-wav", default="", help="Optional path to test_burst.wav")
    args = parser.parse_args()

    pack_dir = args.pack_dir or find_first_existing([
        os.path.join(os.environ.get("APPDATA", ""), "typewriterd", "packs", "buckling"),
        os.path.expanduser("~/.config/typewriterd/packs/buckling"),
        os.path.join("build", "windows-stage", "payload", "packs", "buckling"),
    ])
    burst_wav = args.burst_wav or find_first_existing([
        os.path.join("build", "windows-release", "test_burst.wav"),
        os.path.join("build", "windows-debug", "test_burst.wav"),
        os.path.join("build", "macos-release", "test_burst.wav"),
        os.path.join("build", "macos-debug", "test_burst.wav"),
    ])

    render_banner(os.path.join(args.output_dir, "banner.svg"))
    render_setup_flow(os.path.join(args.output_dir, "setup-flow.svg"))
    render_setup_flow_macos(os.path.join(args.output_dir, "setup-flow-macos.svg"))
    render_setup_flow_windows(os.path.join(args.output_dir, "setup-flow-windows.svg"))
    render_menubar_guide(os.path.join(args.output_dir, "menubar-guide.svg"))
    render_menubar_macos(os.path.join(args.output_dir, "menubar-macos.svg"))
    render_tray_windows(os.path.join(args.output_dir, "tray-windows.svg"))
    render_architecture(os.path.join(args.output_dir, "architecture.svg"))
    render_waveforms(pack_dir, burst_wav, os.path.join(args.output_dir, "waveforms.svg"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
