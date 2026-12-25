#!/usr/bin/env swift
import AppKit
import Foundation

// Renders visual documentation assets for docs/images/ using native AppKit/CoreGraphics
// and real PCM samples from the buckling sound pack and test_burst.wav.

struct RenderConfig {
    var outputDir = "docs/images"
    var packDir = FileManager.default.homeDirectoryForCurrentUser
        .appendingPathComponent(".config/typewriterd/packs/buckling").path
    var burstWav = "build/macos-debug/test_burst.wav"
    var iconPath = "packaging/macos/AppIcon.png"
}

func parseArgs() -> RenderConfig {
    var cfg = RenderConfig()
    let args = CommandLine.arguments
    var i = 1
    while i < args.count {
        switch args[i] {
        case "--output-dir":
            if i + 1 < args.count { cfg.outputDir = args[i + 1]; i += 2 } else { i += 1 }
        case "--pack-dir":
            if i + 1 < args.count { cfg.packDir = args[i + 1]; i += 2 } else { i += 1 }
        case "--burst-wav":
            if i + 1 < args.count { cfg.burstWav = args[i + 1]; i += 2 } else { i += 1 }
        case "--icon-path":
            if i + 1 < args.count { cfg.iconPath = args[i + 1]; i += 2 } else { i += 1 }
        default:
            i += 1
        }
    }
    return cfg
}

// MARK: - Color & Geometry Helpers

func hexColor(_ hex: UInt32, alpha: CGFloat = 1.0) -> NSColor {
    let r = CGFloat((hex >> 16) & 0xFF) / 255.0
    let g = CGFloat((hex >> 8) & 0xFF) / 255.0
    let b = CGFloat(hex & 0xFF) / 255.0
    return NSColor(calibratedRed: r, green: g, blue: b, alpha: alpha)
}

enum Palette {
    static let bgDark = hexColor(0x0D1117)
    static let bgCard = hexColor(0x161B22)
    static let bgSubCard = hexColor(0x1E2530)
    static let bgHighlight = hexColor(0x232B38)
    static let border = hexColor(0x30363D)
    static let borderBright = hexColor(0x444C56)
    static let textPrimary = hexColor(0xF4EFE4)
    static let textSecondary = hexColor(0xB1BAC4)
    static let textMuted = hexColor(0x7D8590)
    static let amber = hexColor(0xFF9E44)
    static let teal = hexColor(0x56D4C2)
    static let blue = hexColor(0x79C0FF)
    static let purple = hexColor(0xD2A8FF)
    static let green = hexColor(0x56D364)
}

// Convert top-left layout coordinates to AppKit bottom-left coordinates.
func rectTop(_ x: CGFloat, _ yTop: CGFloat, _ w: CGFloat, _ h: CGFloat, canvasH: CGFloat) -> NSRect {
    NSRect(x: x, y: canvasH - yTop - h, width: w, height: h)
}

func ptTop(_ x: CGFloat, _ yTop: CGFloat, canvasH: CGFloat) -> NSPoint {
    NSPoint(x: x, y: canvasH - yTop)
}

func sysFont(_ size: CGFloat, _ weight: NSFont.Weight = .regular) -> NSFont {
    NSFont.systemFont(ofSize: size, weight: weight)
}

func monoFont(_ size: CGFloat, _ weight: NSFont.Weight = .regular) -> NSFont {
    NSFont.monospacedSystemFont(ofSize: size, weight: weight)
}

func drawText(_ text: String,
              x: CGFloat,
              yTop: CGFloat,
              w: CGFloat,
              h: CGFloat = 40,
              canvasH: CGFloat,
              font: NSFont,
              color: NSColor,
              align: NSTextAlignment = .left,
              lineSpacing: CGFloat = 2) {
    let para = NSMutableParagraphStyle()
    para.alignment = align
    para.lineSpacing = lineSpacing
    let attrs: [NSAttributedString.Key: Any] = [
        .font: font,
        .foregroundColor: color,
        .paragraphStyle: para
    ]
    let attrStr = NSAttributedString(string: text, attributes: attrs)
    let r = rectTop(x, yTop, w, h, canvasH: canvasH)
    attrStr.draw(with: r, options: [.usesLineFragmentOrigin, .usesFontLeading])
}

func drawRoundedBox(_ rect: NSRect,
                    radius: CGFloat,
                    fill: NSColor,
                    stroke: NSColor? = nil,
                    lineWidth: CGFloat = 1.5,
                    shadowAlpha: CGFloat = 0.0) {
    let path = NSBezierPath(roundedRect: rect, xRadius: radius, yRadius: radius)
    if shadowAlpha > 0, let cg = NSGraphicsContext.current?.cgContext {
        cg.saveGState()
        let shadow = NSShadow()
        shadow.shadowOffset = NSSize(width: 0, height: -6)
        shadow.shadowBlurRadius = 18
        shadow.shadowColor = NSColor(white: 0, alpha: shadowAlpha)
        shadow.set()
        fill.setFill()
        path.fill()
        cg.restoreGState()
    } else {
        fill.setFill()
        path.fill()
    }
    if let stroke = stroke {
        stroke.setStroke()
        path.lineWidth = lineWidth
        path.stroke()
    }
}

func drawBadge(_ text: String,
               x: CGFloat,
               yTop: CGFloat,
               canvasH: CGFloat,
               accent: NSColor,
               fontSize: CGFloat = 12,
               dot: Bool = false) -> CGFloat {
    let f = monoFont(fontSize, .semibold)
    let measured = (text as NSString).size(withAttributes: [.font: f])
    let padX: CGFloat = 12
    let dotSpace: CGFloat = dot ? 14 : 0
    let w = ceil(measured.width) + padX * 2 + dotSpace
    let h: CGFloat = ceil(measured.height) + 10
    let box = rectTop(x, yTop, w, h, canvasH: canvasH)
    drawRoundedBox(box, radius: h / 2.0,
                   fill: accent.withAlphaComponent(0.14),
                   stroke: accent.withAlphaComponent(0.55),
                   lineWidth: 1.2)
    if dot {
        let dotR: CGFloat = 4.0
        let dotRect = NSRect(x: box.minX + padX, y: box.midY - dotR, width: dotR * 2, height: dotR * 2)
        accent.setFill()
        NSBezierPath(ovalIn: dotRect).fill()
    }
    drawText(text, x: x + padX + dotSpace, yTop: yTop + 5, w: w - padX * 2 - dotSpace + 4, h: h,
             canvasH: canvasH, font: f, color: accent)
    return w
}

func drawArrow(from p1: NSPoint, to p2: NSPoint, color: NSColor, lineWidth: CGFloat = 2.2, dashed: Bool = false) {
    let path = NSBezierPath()
    path.move(to: p1)
    path.line(to: p2)
    path.lineWidth = lineWidth
    path.lineCapStyle = .round
    if dashed {
        let pattern: [CGFloat] = [6, 5]
        path.setLineDash(pattern, count: 2, phase: 0)
    }
    color.setStroke()
    path.stroke()

    let angle = atan2(p2.y - p1.y, p2.x - p1.x)
    let headLen: CGFloat = 10
    let spread: CGFloat = 0.44
    let head = NSBezierPath()
    head.move(to: p2)
    head.line(to: NSPoint(x: p2.x - headLen * cos(angle - spread),
                          y: p2.y - headLen * sin(angle - spread)))
    head.line(to: NSPoint(x: p2.x - headLen * cos(angle + spread),
                          y: p2.y - headLen * sin(angle + spread)))
    head.close()
    color.setFill()
    head.fill()
}

func renderCanvas(width: Int, height: Int, outPath: String, draw: (CGContext, CGFloat, CGFloat) -> Void) {
    let w = CGFloat(width)
    let h = CGFloat(height)
    guard let rep = NSBitmapImageRep(
        bitmapDataPlanes: nil,
        pixelsWide: width,
        pixelsHigh: height,
        bitsPerSample: 8,
        samplesPerPixel: 4,
        hasAlpha: true,
        isPlanar: false,
        colorSpaceName: .deviceRGB,
        bytesPerRow: 0,
        bitsPerPixel: 0
    ) else {
        fputs("Failed to allocate bitmap for \(outPath)\n", stderr)
        exit(1)
    }

    NSGraphicsContext.saveGraphicsState()
    let ctx = NSGraphicsContext(bitmapImageRep: rep)
    NSGraphicsContext.current = ctx
    if let cg = ctx?.cgContext {
        cg.setAllowsAntialiasing(true)
        cg.setShouldAntialias(true)
        // Base canvas fill
        Palette.bgDark.setFill()
        NSRect(x: 0, y: 0, width: w, height: h).fill()
        draw(cg, w, h)
    }
    NSGraphicsContext.restoreGraphicsState()

    guard let png = rep.representation(using: .png, properties: [:]) else {
        fputs("Failed to encode PNG: \(outPath)\n", stderr)
        exit(1)
    }
    let url = URL(fileURLWithPath: outPath)
    do {
        try FileManager.default.createDirectory(at: url.deletingLastPathComponent(),
                                                withIntermediateDirectories: true)
        try png.write(to: url)
        print("Rendered \(outPath) (\(width)x\(height))")
    } catch {
        fputs("Failed writing \(outPath): \(error)\n", stderr)
        exit(1)
    }
}

// MARK: - 1. Hero Banner (1280x420)

func renderBanner(cfg: RenderConfig, outPath: String) {
    renderCanvas(width: 1280, height: 420, outPath: outPath) { cg, w, h in
        // Ambient background gradient + top subtle accent border
        let outer = rectTop(20, 20, w - 40, h - 40, canvasH: h)
        drawRoundedBox(outer, radius: 22, fill: Palette.bgCard, stroke: Palette.border, lineWidth: 1.5, shadowAlpha: 0.45)

        cg.saveGState()
        NSBezierPath(roundedRect: outer, xRadius: 22, yRadius: 22).addClip()
        let glow1 = NSGradient(colors: [
            Palette.amber.withAlphaComponent(0.18),
            Palette.amber.withAlphaComponent(0.03),
            Palette.amber.withAlphaComponent(0.0)
        ])
        glow1?.draw(fromCenter: ptTop(230, 210, canvasH: h), radius: 0,
                    toCenter: ptTop(230, 210, canvasH: h), radius: 330, options: [])
        let glow2 = NSGradient(colors: [
            Palette.teal.withAlphaComponent(0.12),
            Palette.teal.withAlphaComponent(0.0)
        ])
        glow2?.draw(fromCenter: ptTop(1120, 90, canvasH: h), radius: 0,
                    toCenter: ptTop(1120, 90, canvasH: h), radius: 280, options: [])

        // Subtle grid pattern in background
        Palette.border.withAlphaComponent(0.22).setStroke()
        for gx in stride(from: CGFloat(60), to: w - 40, by: 48) {
            let line = NSBezierPath()
            line.move(to: NSPoint(x: gx, y: outer.minY))
            line.line(to: NSPoint(x: gx, y: outer.maxY))
            line.lineWidth = 0.7
            line.stroke()
        }
        cg.restoreGState()

        // Render bundled AppIcon.png
        let iconRect = rectTop(74, 72, 276, 276, canvasH: h)
        if let iconImg = NSImage(contentsOfFile: cfg.iconPath) {
            iconImg.draw(in: iconRect)
        } else {
            drawRoundedBox(iconRect, radius: 48, fill: Palette.bgSubCard, stroke: Palette.amber)
        }

        // Right text column
        let textX: CGFloat = 392
        let textW: CGFloat = 820
        var bx = textX
        bx += drawBadge("MACOS AUDIO DAEMON", x: bx, yTop: 72, canvasH: h, accent: Palette.teal, fontSize: 12) + 10
        bx += drawBadge("v0.3.0", x: bx, yTop: 72, canvasH: h, accent: Palette.amber, fontSize: 12) + 10
        _ = drawBadge("Universal arm64 + x86_64", x: bx, yTop: 72, canvasH: h, accent: Palette.blue, fontSize: 12)

        drawText("typewriterd", x: textX, yTop: 118, w: textW, h: 78,
                 canvasH: h, font: sysFont(64, .bold), color: Palette.textPrimary)

        drawText("Context-aware, low-latency IBM Model M & mechanical keystroke audio daemon for macOS.",
                 x: textX, yTop: 204, w: 790, h: 64,
                 canvasH: h, font: sysFont(21, .medium), color: Palette.textSecondary, lineSpacing: 4)

        // Bottom feature pills
        var px = textX
        let pillY: CGFloat = 294
        let pills: [(String, NSColor)] = [
            ("6 Switch Presets + 140Hz Low-Cut", Palette.amber),
            ("Per-Device Profiles + Custom Hotkeys", Palette.teal),
            ("Wait-Free SPSC + Zero-Restart TCC", Palette.green),
            ("3-Tab Prefs UI + Session WPM Stats", Palette.purple)
        ]
        for (idx, item) in pills.enumerated() {
            let yOff: CGFloat = idx < 2 ? pillY : pillY + 42
            if idx == 2 { px = textX }
            px += drawBadge(item.0, x: px, yTop: yOff, canvasH: h, accent: item.1, fontSize: 12.5, dot: true) + 12
        }
    }
}

// MARK: - 2. Architecture Diagram (1440x720)

func drawSubBox(title: String,
                body: String,
                x: CGFloat,
                yTop: CGFloat,
                w: CGFloat,
                h: CGFloat,
                canvasH: CGFloat,
                accent: NSColor) {
    let r = rectTop(x, yTop, w, h, canvasH: canvasH)
    drawRoundedBox(r, radius: 10, fill: Palette.bgSubCard, stroke: accent.withAlphaComponent(0.45), lineWidth: 1.2)
    drawText(title, x: x + 14, yTop: yTop + 10, w: w - 28, h: 22,
             canvasH: canvasH, font: monoFont(12.5, .bold), color: accent)
    drawText(body, x: x + 14, yTop: yTop + 34, w: w - 28, h: h - 42,
             canvasH: canvasH, font: sysFont(12.5, .regular), color: Palette.textSecondary, lineSpacing: 3)
}

func renderArchitecture(outPath: String) {
    renderCanvas(width: 1440, height: 720, outPath: outPath) { _, w, h in
        drawText("Real-Time Audio Pipeline & Threading Architecture",
                 x: 48, yTop: 28, w: w - 96, h: 40,
                 canvasH: h, font: sysFont(28, .bold), color: Palette.textPrimary)
        drawText("Zero heap allocations, zero locks, and zero character translation across the live typing path.",
                 x: 48, yTop: 68, w: w - 96, h: 26,
                 canvasH: h, font: sysFont(15, .regular), color: Palette.textMuted)

        // Column 1: Input Thread
        let col1X: CGFloat = 48
        let col1Y: CGFloat = 112
        let col1W: CGFloat = 382
        let col1H: CGFloat = 408
        drawRoundedBox(rectTop(col1X, col1Y, col1W, col1H, canvasH: h), radius: 14,
                       fill: Palette.bgCard, stroke: Palette.teal.withAlphaComponent(0.65), lineWidth: 1.6, shadowAlpha: 0.3)
        drawText("THREAD 1: INPUT THREAD (USER_INTERACTIVE)",
                 x: col1X + 18, yTop: col1Y + 14, w: col1W - 36, h: 22,
                 canvasH: h, font: monoFont(12, .bold), color: Palette.teal)

        drawSubBox(title: "CGEventTap (.listenOnly)",
                   body: "KeyDown, KeyUp, FlagsChanged, NX_SYSDEFINED.\nTracks simultaneous modifier bitmasks accurately.",
                   x: col1X + 16, yTop: col1Y + 48, w: col1W - 32, h: 74, canvasH: h, accent: Palette.teal)

        drawSubBox(title: "IOHIDManager (kIOHIDOptionsTypeNone)",
                   body: "Captures CapsLock (0x39), Fn/Globe (0x029D),\nand Consumer media keys missed by CG taps.",
                   x: col1X + 16, yTop: col1Y + 132, w: col1W - 32, h: 74, canvasH: h, accent: Palette.teal)

        drawSubBox(title: "KeyRouter + 15 ms Dedup + Velocity",
                   body: "Merges CG + HID IDs, limits auto-repeat Hz,\nadds cadence velocity dynamics, pan & margin bell.",
                   x: col1X + 16, yTop: col1Y + 216, w: col1W - 32, h: 82, canvasH: h, accent: Palette.blue)

        drawSubBox(title: "Privacy & Smart Auto-Mute Guard",
                   body: "Keycode + action only; auto-mutes on Secure Input,\nBuilt-in Speaker, Active Mic, or App Bundle rules.",
                   x: col1X + 16, yTop: col1Y + 308, w: col1W - 32, h: 82, canvasH: h, accent: Palette.green)

        // Bridge: SPSC Ring Buffer
        let brX: CGFloat = 486
        let brY: CGFloat = 208
        let brW: CGFloat = 204
        let brH: CGFloat = 212
        drawRoundedBox(rectTop(brX, brY, brW, brH, canvasH: h), radius: 14,
                       fill: Palette.bgHighlight, stroke: Palette.amber, lineWidth: 1.8, shadowAlpha: 0.35)
        drawText("WAIT-FREE BRIDGE",
                 x: brX + 16, yTop: brY + 16, w: brW - 32, h: 20,
                 canvasH: h, font: monoFont(12, .bold), color: Palette.amber, align: .center)
        drawText("SpscRingBuffer\n<SoundTrigger, 512>",
                 x: brX + 10, yTop: brY + 46, w: brW - 20, h: 48,
                 canvasH: h, font: monoFont(13.5, .bold), color: Palette.textPrimary, align: .center, lineSpacing: 3)
        drawText("alignas(64) head/tail\nacquire / release atomics\n16-byte POD payload\n\ntriggers_dropped=0 metric",
                 x: brX + 16, yTop: brY + 102, w: brW - 32, h: 96,
                 canvasH: h, font: sysFont(12, .regular), color: Palette.textSecondary, align: .center, lineSpacing: 2)

        // Column 3: CoreAudio RT Render Thread
        let col3X: CGFloat = 746
        let col3Y: CGFloat = 112
        let col3W: CGFloat = 646
        let col3H: CGFloat = 408
        drawRoundedBox(rectTop(col3X, col3Y, col3W, col3H, canvasH: h), radius: 14,
                       fill: Palette.bgCard, stroke: Palette.amber.withAlphaComponent(0.7), lineWidth: 1.6, shadowAlpha: 0.3)
        drawText("THREAD 2: COREAUDIO RT RENDER CALLBACK (ZERO LOCKS / ZERO ALLOC)",
                 x: col3X + 18, yTop: col3Y + 14, w: col3W - 36, h: 22,
                 canvasH: h, font: monoFont(12.5, .bold), color: Palette.amber)

        drawSubBox(title: "PolyphonicMixer (64-Voice DSP)",
                   body: "- Linear resampling & de-click steal\n- ~140 Hz low-cut HPF (desk thump trim)\n- Stereo early reflections & panner\n- tanhf(0.9x) soft limiter",
                   x: col3X + 18, yTop: col3Y + 48, w: 299, h: 170, canvasH: h, accent: Palette.amber)

        drawSubBox(title: "SoundBank (Atomic + Epoch)",
                   body: "- 23 slots + peak normalization\n- 5 DSP presets + WAV/Mechvibes\n- Per-device UID profile swap\n- render_epoch_ reclamation",
                   x: col3X + 329, yTop: col3Y + 48, w: 299, h: 170, canvasH: h, accent: Palette.amber)

        drawSubBox(title: "CoreAudio DefaultOutput AU (AURenderCallback -> HAL)",
                   body: "Outputs non-interleaved float32 stereo frames to default output route, queries persistent HAL UID,\ndetects Built-in Speaker (DataSource), and counts silent tail frames before Auto-Idle suspend.",
                   x: col3X + 18, yTop: col3Y + 234, w: col3W - 36, h: 156, canvasH: h, accent: Palette.green)

        // Arrows connecting Col 1 <-> SPSC <-> Col 3
        drawArrow(from: ptTop(col1X + col1W, 314, canvasH: h),
                  to: ptTop(brX - 4, 314, canvasH: h), color: Palette.teal, lineWidth: 2.6)
        drawText("push()", x: col1X + col1W + 2, yTop: 288, w: brX - (col1X + col1W) - 4, h: 18, canvasH: h,
                 font: monoFont(11, .bold), color: Palette.teal, align: .center)

        drawArrow(from: ptTop(brX + brW, 314, canvasH: h),
                  to: ptTop(col3X - 4, 314, canvasH: h), color: Palette.amber, lineWidth: 2.6)
        drawText("pop()", x: brX + brW + 2, yTop: 288, w: col3X - (brX + brW) - 4, h: 18, canvasH: h,
                 font: monoFont(11, .bold), color: Palette.amber, align: .center)

        // Bottom Row: Thread 3 & Thread 4
        let botY: CGFloat = 556
        let botH: CGFloat = 134
        let cardW: CGFloat = 656

        drawRoundedBox(rectTop(48, botY, cardW, botH, canvasH: h), radius: 14,
                       fill: Palette.bgCard, stroke: Palette.blue.withAlphaComponent(0.65), lineWidth: 1.5, shadowAlpha: 0.25)
        drawText("THREAD 3: AUDIO LIFECYCLE, CONTEXT & IPC SERVER",
                 x: 66, yTop: botY + 14, w: cardW - 36, h: 20,
                 canvasH: h, font: monoFont(12.5, .bold), color: Palette.blue)
        drawText("- Wake pipe + Auto-Idle AudioUnit suspend + HAL UID profile switcher & mic monitor\n- Zero-restart Input Monitoring 2s recovery poll + SessionStats rolling 60s WPM ring\n- POSIX AF_UNIX ControlServer (status, stats, set, pack, reload) + flock singleton lock",
                 x: 66, yTop: botY + 42, w: cardW - 36, h: 80,
                 canvasH: h, font: sysFont(13, .regular), color: Palette.textSecondary, lineSpacing: 4)

        drawRoundedBox(rectTop(736, botY, cardW, botH, canvasH: h), radius: 14,
                       fill: Palette.bgCard, stroke: Palette.purple.withAlphaComponent(0.65), lineWidth: 1.5, shadowAlpha: 0.25)
        drawText("THREAD 4: MAIN THREAD (APPKIT & CONTEXT UI)",
                 x: 754, yTop: botY + 14, w: cardW - 36, h: 20,
                 canvasH: h, font: monoFont(12.5, .bold), color: Palette.purple)
        drawText("- Localized (EN/KO) NSStatusItem slider + Stats row & 3-tab Preferences window (Cmd+,)\n- App Rules GUI editor, Hotkey Recorder, NSWorkspace bundle monitor & SMAppService\n- NSWorkspaceWillSleep/DidWake reset + explicit-click GitHub release update check",
                 x: 754, yTop: botY + 42, w: cardW - 36, h: 80,
                 canvasH: h, font: sysFont(13, .regular), color: Palette.textSecondary, lineSpacing: 4)

        // Vertical coordination arrows
        drawArrow(from: ptTop(246, botY, canvasH: h),
                  to: ptTop(246, col1Y + col1H + 4, canvasH: h),
                  color: Palette.blue.withAlphaComponent(0.85), lineWidth: 2.0, dashed: true)
        drawText("reload / pause", x: 118, yTop: 528, w: 120, h: 18, canvasH: h,
                 font: monoFont(11, .medium), color: Palette.blue, align: .right)

        drawArrow(from: ptTop(900, col3Y + col3H, canvasH: h),
                  to: ptTop(900, botY - 4, canvasH: h),
                  color: Palette.amber.withAlphaComponent(0.85), lineWidth: 2.0, dashed: true)
        drawText("wake pipe / idle", x: 910, yTop: 528, w: 136, h: 18, canvasH: h,
                 font: monoFont(11, .medium), color: Palette.amber)

        drawArrow(from: ptTop(1220, botY, canvasH: h),
                  to: ptTop(1220, col3Y + col3H + 4, canvasH: h),
                  color: Palette.purple.withAlphaComponent(0.85), lineWidth: 2.0, dashed: true)
        drawText("bank swap / start-stop", x: 1034, yTop: 528, w: 176, h: 18, canvasH: h,
                 font: monoFont(11, .medium), color: Palette.purple, align: .right)
    }
}

// MARK: - 3. Waveform Comparison from Real WAV Files (1440x760)

struct WavData {
    let sampleRate: Int
    let channels: Int
    let bitsPerSample: Int
    let monoSamples: [Float]
    var durationMs: Double {
        guard sampleRate > 0 else { return 0 }
        return Double(monoSamples.count) * 1000.0 / Double(sampleRate)
    }
    var peakAbs: Float {
        monoSamples.reduce(0.0) { max($0, abs($1)) }
    }
}

func readU16LE(_ data: Data, _ offset: Int) -> UInt16 {
    UInt16(data[offset]) | (UInt16(data[offset + 1]) << 8)
}

func readU32LE(_ data: Data, _ offset: Int) -> UInt32 {
    UInt32(data[offset]) |
    (UInt32(data[offset + 1]) << 8) |
    (UInt32(data[offset + 2]) << 16) |
    (UInt32(data[offset + 3]) << 24)
}

func loadWavMono(_ path: String) -> WavData? {
    guard let data = try? Data(contentsOf: URL(fileURLWithPath: path)), data.count >= 44 else {
        return nil
    }
    let riff = String(data: data[0..<4], encoding: .ascii)
    let wave = String(data: data[8..<12], encoding: .ascii)
    guard riff == "RIFF", wave == "WAVE" else { return nil }

    var audioFmt: UInt16 = 0
    var channels: UInt16 = 0
    var sampleRate: UInt32 = 0
    var bitsPerSample: UInt16 = 0
    var pcmData: Data?

    var offset = 12
    while offset + 8 <= data.count {
        let cid = String(data: data[offset..<(offset + 4)], encoding: .ascii) ?? ""
        let csize = Int(readU32LE(data, offset + 4))
        let bodyStart = offset + 8
        let bodyEnd = min(data.count, bodyStart + csize)
        if cid == "fmt ", bodyEnd - bodyStart >= 16 {
            audioFmt = readU16LE(data, bodyStart)
            channels = readU16LE(data, bodyStart + 2)
            sampleRate = readU32LE(data, bodyStart + 4)
            bitsPerSample = readU16LE(data, bodyStart + 14)
        } else if cid == "data" {
            pcmData = data.subdata(in: bodyStart..<bodyEnd)
        }
        offset = bodyStart + csize + (csize & 1)
    }

    guard audioFmt == 1, bitsPerSample == 16, channels >= 1, sampleRate > 0, let raw = pcmData else {
        return nil
    }
    let frameBytes = Int(channels) * 2
    let frameCount = raw.count / frameBytes
    var mono = [Float](repeating: 0, count: frameCount)
    raw.withUnsafeBytes { ptr in
        let base = ptr.bindMemory(to: Int16.self)
        let ch = Int(channels)
        for i in 0..<frameCount {
            var acc: Float = 0
            for c in 0..<ch {
                acc += Float(Int16(littleEndian: base[i * ch + c])) / 32768.0
            }
            mono[i] = acc / Float(ch)
        }
    }
    return WavData(sampleRate: Int(sampleRate),
                   channels: Int(channels),
                   bitsPerSample: Int(bitsPerSample),
                   monoSamples: mono)
}

func drawWaveformCard(title: String,
                      subtitle: String,
                      wav: WavData?,
                      maxWindowMs: Double?,
                      x: CGFloat,
                      yTop: CGFloat,
                      w: CGFloat,
                      h: CGFloat,
                      canvasH: CGFloat,
                      accent: NSColor) {
    drawRoundedBox(rectTop(x, yTop, w, h, canvasH: canvasH), radius: 14,
                   fill: Palette.bgCard, stroke: accent.withAlphaComponent(0.6), lineWidth: 1.5, shadowAlpha: 0.3)

    drawText(title, x: x + 20, yTop: yTop + 14, w: w - 40, h: 24,
             canvasH: canvasH, font: sysFont(17, .bold), color: Palette.textPrimary)

    guard let wav = wav, !wav.monoSamples.isEmpty else {
        drawText("WAV missing", x: x + 20, yTop: yTop + 56, w: w - 40, h: 24,
                 canvasH: canvasH, font: monoFont(13, .medium), color: Palette.amber)
        return
    }

    let peakDb = wav.peakAbs > 1e-6 ? 20.0 * log10(Double(wav.peakAbs)) : -96.0
    let durStr = String(format: "%.0f", wav.durationMs)
    let peakStr = String(format: "%.1f", peakDb)
    let meta = "\(subtitle) | \(wav.sampleRate) Hz, \(wav.channels)ch, \(durStr) ms | peak \(peakStr) dBFS"
    drawText(meta, x: x + 20, yTop: yTop + 40, w: w - 40, h: 20,
             canvasH: canvasH, font: monoFont(11.5, .medium), color: accent)

    let plotX = x + 48
    let plotYTop = yTop + 72
    let plotW = w - 72
    let plotH = h - 106
    let plotRect = rectTop(plotX, plotYTop, plotW, plotH, canvasH: canvasH)
    drawRoundedBox(plotRect, radius: 8, fill: Palette.bgDark, stroke: Palette.border, lineWidth: 1.0)

    // Grid lines (-0.5, 0, +0.5)
    for norm in [-0.5, 0.0, 0.5] {
        let gy = plotRect.midY + CGFloat(norm) * (plotH * 0.44)
        let gl = NSBezierPath()
        gl.move(to: NSPoint(x: plotRect.minX + 1, y: gy))
        gl.line(to: NSPoint(x: plotRect.maxX - 1, y: gy))
        gl.lineWidth = norm == 0 ? 1.0 : 0.7
        (norm == 0 ? Palette.borderBright : Palette.border.withAlphaComponent(0.45)).setStroke()
        gl.stroke()
    }

    // Determine visible sample count cleanly
    let windowMs = maxWindowMs ?? wav.durationMs
    let targetSamples = min(wav.monoSamples.count,
                            max(1, Int(Double(wav.sampleRate) * (windowMs / 1000.0))))

    // Y-axis labels
    drawText("+1.0", x: x + 8, yTop: plotYTop + 2, w: 36, h: 16, canvasH: canvasH,
             font: monoFont(9.5, .regular), color: Palette.textMuted, align: .right)
    drawText("0.0", x: x + 8, yTop: plotYTop + plotH / 2 - 7, w: 36, h: 16, canvasH: canvasH,
             font: monoFont(9.5, .regular), color: Palette.textMuted, align: .right)
    drawText("-1.0", x: x + 8, yTop: plotYTop + plotH - 16, w: 36, h: 16, canvasH: canvasH,
             font: monoFont(9.5, .regular), color: Palette.textMuted, align: .right)

    // Min/max + RMS envelope per horizontal column
    let cols = Int(plotW) - 4
    let halfScale = plotH * 0.45
    let gainScale: Float = wav.peakAbs > 0.01 ? min(1.0 / max(wav.peakAbs, 0.5), 1.4) : 1.0

    for c in 0..<cols {
        let s0 = (c * targetSamples) / cols
        let s1 = max(s0 + 1, ((c + 1) * targetSamples) / cols)
        var lo: Float = 0
        var hi: Float = 0
        var sumSq: Float = 0
        var n = 0
        for idx in s0..<min(s1, targetSamples) {
            let v = wav.monoSamples[idx] * gainScale
            if idx == s0 { lo = v; hi = v } else {
                if v < lo { lo = v }
                if v > hi { hi = v }
            }
            sumSq += v * v
            n += 1
        }
        let rms = n > 0 ? sqrt(sumSq / Float(n)) : 0
        let px = plotRect.minX + 2 + CGFloat(c)

        let yLo = plotRect.midY + CGFloat(max(-1.0, min(1.0, lo))) * halfScale
        let yHi = plotRect.midY + CGFloat(max(-1.0, min(1.0, hi))) * halfScale
        let peakPath = NSBezierPath()
        peakPath.move(to: NSPoint(x: px, y: min(yLo, plotRect.midY - 0.6)))
        peakPath.line(to: NSPoint(x: px, y: max(yHi, plotRect.midY + 0.6)))
        peakPath.lineWidth = 1.1
        accent.withAlphaComponent(0.50).setStroke()
        peakPath.stroke()

        let rPx = CGFloat(min(1.0, rms)) * halfScale
        if rPx > 0.5 {
            let rmsPath = NSBezierPath()
            rmsPath.move(to: NSPoint(x: px, y: plotRect.midY - rPx))
            rmsPath.line(to: NSPoint(x: px, y: plotRect.midY + rPx))
            rmsPath.lineWidth = 1.1
            accent.setStroke()
            rmsPath.stroke()
        }
    }

    // Time axis ticks
    let tickCount = 4
    let axisYTop = plotYTop + plotH + 6
    for t in 0...tickCount {
        let frac = CGFloat(t) / CGFloat(tickCount)
        let ms = windowMs * Double(frac)
        let tx = plotX + frac * plotW
        let label = ms >= 1000 ? String(format: "%.1fs", ms / 1000.0) : String(format: "%.0f ms", ms)
        let lx = t == 0 ? tx : (t == tickCount ? tx - 56 : tx - 28)
        let align: NSTextAlignment = t == 0 ? .left : (t == tickCount ? .right : .center)
        drawText(label, x: lx, yTop: axisYTop, w: 56, h: 16, canvasH: canvasH,
                 font: monoFont(10, .medium), color: Palette.textMuted, align: align)
    }
}

func renderWaveforms(cfg: RenderConfig, outPath: String) {
    let wKeyDown = loadWavMono("\(cfg.packDir)/10-1.wav")
    let wSpaceDown = loadWavMono("\(cfg.packDir)/39-1.wav")
    let wKeyUp = loadWavMono("\(cfg.packDir)/10-0.wav")
    let wBurst = loadWavMono(cfg.burstWav)

    renderCanvas(width: 1440, height: 760, outPath: outPath) { _, w, h in
        drawText("Measured Acoustic Waveforms (IBM Model M & 180-WPM Burst)",
                 x: 48, yTop: 28, w: w - 96, h: 40,
                 canvasH: h, font: sysFont(28, .bold), color: Palette.textPrimary)
        drawText("Real PCM envelopes showing sharp buckling-spring onset, chassis thump, key release, and 64-voice limiting.",
                 x: 48, yTop: 68, w: w - 96, h: 24,
                 canvasH: h, font: sysFont(15, .regular), color: Palette.textMuted)

        let cardW: CGFloat = 656
        let cardH: CGFloat = 294
        let gap: CGFloat = 32
        let yRow1: CGFloat = 112
        let yRow2: CGFloat = yRow1 + cardH + gap

        drawWaveformCard(title: "1. Standard Key Press (IBM Model M)",
                         subtitle: "pack/buckling/10-1.wav",
                         wav: wKeyDown, maxWindowMs: 160,
                         x: 48, yTop: yRow1, w: cardW, h: cardH, canvasH: h, accent: Palette.amber)

        drawWaveformCard(title: "2. Spacebar Press (Chassis Resonance)",
                         subtitle: "pack/buckling/39-1.wav",
                         wav: wSpaceDown, maxWindowMs: 160,
                         x: 48 + cardW + gap, yTop: yRow1, w: cardW, h: cardH, canvasH: h, accent: Palette.teal)

        drawWaveformCard(title: "3. Key Release Transient (Key-Up)",
                         subtitle: "pack/buckling/10-0.wav",
                         wav: wKeyUp, maxWindowMs: 160,
                         x: 48, yTop: yRow2, w: cardW, h: cardH, canvasH: h, accent: Palette.blue)

        drawWaveformCard(title: "4. 180-WPM Polyphonic Stress Burst (Bounded <= 0 dBFS)",
                         subtitle: "test_burst.wav (C++ mixer test)",
                         wav: wBurst, maxWindowMs: nil,
                         x: 48 + cardW + gap, yTop: yRow2, w: cardW, h: cardH, canvasH: h, accent: Palette.purple)
    }
}

// MARK: - 4. macOS Menu Bar & CLI Control Guide (1320x640)

func renderMenuBarGuide(cfg: RenderConfig, outPath: String) {
    renderCanvas(width: 1320, height: 640, outPath: outPath) { _, w, h in
        drawText("macOS Menu Bar & CLI Control Guide",
                 x: 48, yTop: 28, w: w - 96, h: 40,
                 canvasH: h, font: sysFont(28, .bold), color: Palette.textPrimary)
        drawText("Live status monitoring, sound pack hot-swapping, Login Item management, and matching typewriterctl CLI.",
                 x: 48, yTop: 68, w: w - 96, h: 24,
                 canvasH: h, font: sysFont(15, .regular), color: Palette.textMuted)

        // Left: Mock macOS Desktop Stage
        let stageX: CGFloat = 48
        let stageY: CGFloat = 104
        let stageW: CGFloat = 656
        let stageH: CGFloat = 508
        drawRoundedBox(rectTop(stageX, stageY, stageW, stageH, canvasH: h), radius: 16,
                       fill: hexColor(0x121824), stroke: Palette.border, lineWidth: 1.5, shadowAlpha: 0.4)

        // Top simulated macOS Menu Bar
        let barH: CGFloat = 34
        let barRect = rectTop(stageX, stageY, stageW, barH, canvasH: h)
        let barPath = NSBezierPath(roundedRect: barRect, xRadius: 16, yRadius: 16)
        hexColor(0x202736).setFill()
        barPath.fill()
        // Square off bottom corners of bar strip
        NSRect(x: barRect.minX, y: barRect.minY, width: barRect.width, height: 14).fill()

        // Authentic left macOS app menus + right-hand highlighted status bar extra
        drawText("Terminal    File    Edit    Shell    Window",
                 x: stageX + 20, yTop: stageY + 8, w: 360, h: 20,
                 canvasH: h, font: sysFont(12.5, .medium), color: Palette.textMuted.withAlphaComponent(0.65))

        // Highlighted TypewriterDaemon NSStatusItem pill on the right menu extras
        let iconPill = rectTop(stageX + 432, stageY + 4, 40, 26, canvasH: h)
        drawRoundedBox(iconPill, radius: 6, fill: hexColor(0x3B4760), stroke: Palette.amber.withAlphaComponent(0.75), lineWidth: 1.1)
        if let appIcon = NSImage(contentsOfFile: cfg.iconPath) {
            appIcon.draw(in: rectTop(stageX + 441, stageY + 6, 22, 22, canvasH: h))
        }
        drawText("Wi-Fi   100%   Fri 18:30",
                 x: stageX + 480, yTop: stageY + 8, w: 158, h: 20,
                 canvasH: h, font: sysFont(12.5, .medium), color: Palette.textSecondary, align: .right)

        // Primary Dropdown Card
        let menuX = stageX + 26
        let menuY = stageY + 44
        let menuW: CGFloat = 342
        let menuH: CGFloat = 446
        drawRoundedBox(rectTop(menuX, menuY, menuW, menuH, canvasH: h), radius: 12,
                       fill: hexColor(0x1F2633), stroke: Palette.borderBright, lineWidth: 1.4, shadowAlpha: 0.55)

        // Connector from highlighted status bar icon down to dropdown top-right header
        let dropLink = NSBezierPath()
        dropLink.move(to: ptTop(stageX + 452, stageY + 32, canvasH: h))
        dropLink.line(to: ptTop(menuX + menuW - 24, menuY, canvasH: h))
        dropLink.lineWidth = 1.4
        dropLink.setLineDash([4, 4], count: 2, phase: 0)
        Palette.amber.withAlphaComponent(0.55).setStroke()
        dropLink.stroke()

        struct MenuEntry {
            let label: String
            let trailing: String
            let kind: Int // 0 normal, 1 dimmed header, 2 separator, 3 active-selected, 4 checked, 5 volume slider
        }
        let entries: [MenuEntry] = [
            MenuEntry(label: "TypewriterDaemon 0.3.0 - Active", trailing: "", kind: 1),
            MenuEntry(label: "Today: 1,420 keys (68 WPM)", trailing: "", kind: 1),
            MenuEntry(label: "Pause Sound", trailing: "^Opt+Cmd+M", kind: 0),
            MenuEntry(label: "", trailing: "", kind: 2),
            MenuEntry(label: "Volume", trailing: "80%", kind: 5),
            MenuEntry(label: "", trailing: "", kind: 2),
            MenuEntry(label: "Sound Pack", trailing: ">", kind: 3),
            MenuEntry(label: "Smart Auto-Mute", trailing: ">", kind: 0),
            MenuEntry(label: "Test Sound", trailing: ">", kind: 0),
            MenuEntry(label: "", trailing: "", kind: 2),
            MenuEntry(label: "Preferences...", trailing: "Cmd+,", kind: 0),
            MenuEntry(label: "Launch at Login", trailing: "", kind: 4),
            MenuEntry(label: "Input Monitoring Settings...", trailing: "", kind: 0),
            MenuEntry(label: "Reload Config / Check Updates", trailing: "", kind: 0),
            MenuEntry(label: "", trailing: "", kind: 2),
            MenuEntry(label: "Quit TypewriterDaemon", trailing: "Cmd+Q", kind: 0)
        ]

        var curY = menuY + 10
        var soundPackMidY: CGFloat = 0
        var statusMidY: CGFloat = 0
        var pauseMidY: CGFloat = 0
        var prefsMidY: CGFloat = 0
        var smartMidY: CGFloat = 0

        for entry in entries {
            if entry.kind == 2 {
                let sepY = curY + 4
                let sep = NSBezierPath()
                sep.move(to: ptTop(menuX + 12, sepY, canvasH: h))
                sep.line(to: ptTop(menuX + menuW - 12, sepY, canvasH: h))
                sep.lineWidth = 1.0
                Palette.border.setStroke()
                sep.stroke()
                curY += 10
                continue
            }

            if entry.kind == 5 {
                let rowH: CGFloat = 42
                drawText("Volume", x: menuX + 20, yTop: curY + 2, w: 100, h: 16,
                         canvasH: h, font: sysFont(11.5, .medium), color: Palette.textMuted)
                drawText(entry.trailing, x: menuX + menuW - 60, yTop: curY + 2, w: 42, h: 16,
                         canvasH: h, font: monoFont(11.5, .semibold), color: Palette.textSecondary, align: .right)
                let track = rectTop(menuX + 20, curY + 24, menuW - 40, 5, canvasH: h)
                drawRoundedBox(track, radius: 2.5, fill: hexColor(0x3A4356))
                let fillW = (menuW - 40) * 0.80
                drawRoundedBox(rectTop(menuX + 20, curY + 24, fillW, 5, canvasH: h), radius: 2.5, fill: Palette.blue)
                let knob = rectTop(menuX + 20 + fillW - 7, curY + 20, 14, 14, canvasH: h)
                Palette.textPrimary.setFill()
                NSBezierPath(ovalIn: knob).fill()
                curY += rowH
                continue
            }

            let rowH: CGFloat = 27
            if entry.kind == 3 {
                drawRoundedBox(rectTop(menuX + 8, curY, menuW - 16, rowH - 1, canvasH: h),
                               radius: 6, fill: hexColor(0x2856B8))
            }

            if entry.kind == 4 {
                drawText("[x]", x: menuX + 12, yTop: curY + 5, w: 28, h: 18,
                         canvasH: h, font: monoFont(11.5, .bold), color: Palette.green)
            }

            let txtColor: NSColor = entry.kind == 1 ? Palette.textMuted : Palette.textPrimary
            let f = entry.kind == 1 ? sysFont(12, .semibold) : sysFont(13, .regular)
            drawText(entry.label, x: menuX + 38, yTop: curY + 5, w: menuW - 96, h: 20,
                     canvasH: h, font: f, color: txtColor)
            if !entry.trailing.isEmpty {
                drawText(entry.trailing, x: menuX + menuW - 96, yTop: curY + 5, w: 80, h: 18,
                         canvasH: h, font: monoFont(11, .medium),
                         color: entry.kind == 3 ? Palette.textPrimary : Palette.textMuted, align: .right)
            }

            let mid = curY + rowH / 2
            if entry.label.hasPrefix("TypewriterDaemon") { statusMidY = mid }
            if entry.label == "Pause Sound" { pauseMidY = mid }
            if entry.label == "Sound Pack" { soundPackMidY = mid }
            if entry.label == "Smart Auto-Mute" { smartMidY = mid }
            if entry.label == "Preferences..." { prefsMidY = mid }

            curY += rowH
        }

        // Submenu Card popped out next to Sound Pack >
        let subX = menuX + menuW + 8
        let subY = soundPackMidY - 24
        let subW: CGFloat = 258
        let subH: CGFloat = 194
        drawRoundedBox(rectTop(subX, subY, subW, subH, canvasH: h), radius: 10,
                       fill: hexColor(0x252D3D), stroke: Palette.borderBright, lineWidth: 1.4, shadowAlpha: 0.55)
        let packs = [
            ("Buckling Spring (IBM Model M)", true),
            ("Buckling Spring (Built-in DSP)", false),
            ("Typewriter (Built-in DSP)", false),
            ("Topre Electro-Capacitive (DSP)", false),
            ("Creamy Linear (DSP)", false),
            ("MX Blue Clicky (DSP)", false)
        ]
        for (idx, p) in packs.enumerated() {
            let py = subY + 10 + CGFloat(idx) * 29
            if p.1 {
                drawText("*", x: subX + 12, yTop: py + 4, w: 16, h: 20,
                         canvasH: h, font: monoFont(14, .bold), color: Palette.amber)
            }
            drawText(p.0, x: subX + 28, yTop: py + 4, w: subW - 36, h: 20,
                     canvasH: h, font: sysFont(12, p.1 ? .semibold : .regular),
                     color: p.1 ? Palette.textPrimary : Palette.textSecondary)
        }

        // Right Column: Structured CLI + Behavior Callouts
        let callX: CGFloat = 736
        let callW: CGFloat = 536
        let callouts: [(String, String, String, NSColor, CGFloat)] = [
            ("1. Live Status & Session Stats",
             "typewriterctl status | stats [--reset]",
             "Shows CG/HID grants, active HAL UID, per-device profile state, and memory-only WPM stats.",
             Palette.teal, statusMidY),
            ("2. Custom Hotkeys & Live Volume",
             "typewriterctl toggle | volume 80 | set <k> <v>",
             "Continuous slider, custom toggle & next-pack hotkeys, and CLI `set` sync with config.json.",
             Palette.blue, pauseMidY),
            ("3. 6 Presets, Low-Cut & Device Profiles",
             "typewriterctl set low_cut_enabled on",
             "Swap 6 packs, trim desk rumble (~140 Hz HPF), and auto-switch profiles per DAC or AirPods.",
             Palette.amber, soundPackMidY),
            ("4. Smart Auto-Mute & App Rules GUI",
             "typewriterctl set mute_on_builtin_speaker on",
             "Mutes on internal speaker, active mic, Secure Input, or GUI-edited app bundle rules.",
             Palette.green, smartMidY),
            ("5. 3-Tab Preferences UI & Zero-Restart TCC",
             "Preferences Window (Cmd+,) & Launch at Login",
             "Audio/Device, Automation/Hotkeys, and Session Stats tabs plus 2s TCC auto-recovery.",
             Palette.purple, prefsMidY)
        ]

        var cy: CGFloat = 104
        for item in callouts {
            let ch: CGFloat = 94
            drawRoundedBox(rectTop(callX, cy, callW, ch, canvasH: h), radius: 12,
                           fill: Palette.bgCard, stroke: item.3.withAlphaComponent(0.55), lineWidth: 1.3)
            drawText(item.0, x: callX + 16, yTop: cy + 8, w: callW - 32, h: 20,
                     canvasH: h, font: sysFont(14, .bold), color: item.3)
            _ = drawBadge(item.1, x: callX + 16, yTop: cy + 31, canvasH: h, accent: item.3, fontSize: 10.5)
            drawText(item.2, x: callX + 16, yTop: cy + 59, w: callW - 32, h: 32,
                     canvasH: h, font: sysFont(11.5, .regular), color: Palette.textSecondary, lineSpacing: 1.5)

            // Connector line from right edge of stage to callout left
            let dotX = stageX + stageW - 6
            let targetY = cy + ch / 2
            let guide = NSBezierPath()
            guide.move(to: ptTop(dotX, item.4, canvasH: h))
            guide.line(to: ptTop(callX - 4, targetY, canvasH: h))
            guide.lineWidth = 1.4
            let dash: [CGFloat] = [4, 4]
            guide.setLineDash(dash, count: 2, phase: 0)
            item.3.withAlphaComponent(0.65).setStroke()
            guide.stroke()

            cy += ch + 9
        }
    }
}

// MARK: - 5. Setup Flow Diagram (1440x460)

func renderSetupFlow(outPath: String) {
    renderCanvas(width: 1440, height: 460, outPath: outPath) { _, w, h in
        drawText("3-Step Onboarding Flow (macOS 13+ Universal)",
                 x: 48, yTop: 28, w: w - 96, h: 40,
                 canvasH: h, font: sysFont(28, .bold), color: Palette.textPrimary)
        drawText("From DMG/PKG installation and Input Monitoring approval to persistent background operation.",
                 x: 48, yTop: 68, w: w - 96, h: 24,
                 canvasH: h, font: sysFont(15, .regular), color: Palette.textMuted)

        let cardW: CGFloat = 412
        let cardH: CGFloat = 304
        let cardY: CGFloat = 114
        let gap: CGFloat = 54

        struct StepCard {
            let num: String
            let title: String
            let subtitle: String
            let cmd: String
            let detail: String
            let accent: NSColor
        }

        let steps: [StepCard] = [
            StepCard(
                num: "STEP 01",
                title: "Install Universal Bundle",
                subtitle: "Drag TypewriterDaemon.app to /Applications\nvia .dmg, or run the .pkg installer (includes\n/usr/local/bin/typewriterctl symlink).",
                cmd: "xattr -dr com.apple.quarantine \\\n  /Applications/TypewriterDaemon.app",
                detail: "Standard releases bundle 64 IBM Model M WAVs + built-in DSP fallback.",
                accent: Palette.amber
            ),
            StepCard(
                num: "STEP 02",
                title: "Grant Input Monitoring",
                subtitle: "Open TypewriterDaemon.app and click\n\"Grant Input Monitoring Permission...\"\nin System Settings > Privacy & Security.",
                cmd: "/Applications/TypewriterDaemon.app/\nContents/MacOS/typewriterd --check-permissions",
                detail: "Confirm CG=granted and HID=granted; attaches automatically within 2s (no restart).",
                accent: Palette.teal
            ),
            StepCard(
                num: "STEP 03",
                title: "Type Anywhere & Auto-Start",
                subtitle: "Works immediately across every app.\nToggle \"Launch at Login\" in the menu bar\nto start cleanly via SMAppService.",
                cmd: "typewriterctl status",
                detail: "Auto-mutes in password fields (Secure Input) & idles CPU when silent.",
                accent: Palette.green
            )
        ]

        for (idx, step) in steps.enumerated() {
            let cx = 48 + CGFloat(idx) * (cardW + gap)
            drawRoundedBox(rectTop(cx, cardY, cardW, cardH, canvasH: h), radius: 16,
                           fill: Palette.bgCard, stroke: step.accent.withAlphaComponent(0.65), lineWidth: 1.6, shadowAlpha: 0.35)

            _ = drawBadge(step.num, x: cx + 22, yTop: cardY + 20, canvasH: h, accent: step.accent, fontSize: 12)
            drawText(step.title, x: cx + 22, yTop: cardY + 56, w: cardW - 44, h: 30,
                     canvasH: h, font: sysFont(21, .bold), color: Palette.textPrimary)
            drawText(step.subtitle, x: cx + 22, yTop: cardY + 94, w: cardW - 44, h: 68,
                     canvasH: h, font: sysFont(13.5, .regular), color: Palette.textSecondary, lineSpacing: 3)

            // Terminal snippet box inside step card
            let termRect = rectTop(cx + 22, cardY + 170, cardW - 44, 58, canvasH: h)
            drawRoundedBox(termRect, radius: 8, fill: Palette.bgDark, stroke: Palette.border, lineWidth: 1.0)
            drawText(step.cmd, x: cx + 32, yTop: cardY + 178, w: cardW - 64, h: 46,
                     canvasH: h, font: monoFont(11, .medium), color: step.accent, lineSpacing: 2)

            drawText(step.detail, x: cx + 22, yTop: cardY + 240, w: cardW - 44, h: 46,
                     canvasH: h, font: sysFont(12.5, .regular), color: Palette.textMuted, lineSpacing: 2)

            if idx < steps.count - 1 {
                drawArrow(from: ptTop(cx + cardW + 8, cardY + cardH / 2, canvasH: h),
                          to: ptTop(cx + cardW + gap - 10, cardY + cardH / 2, canvasH: h),
                          color: Palette.borderBright, lineWidth: 3.0)
            }
        }
    }
}

let cfg = parseArgs()
renderBanner(cfg: cfg, outPath: "\(cfg.outputDir)/banner.png")
renderArchitecture(outPath: "\(cfg.outputDir)/architecture.png")
renderWaveforms(cfg: cfg, outPath: "\(cfg.outputDir)/waveforms.png")
renderMenuBarGuide(cfg: cfg, outPath: "\(cfg.outputDir)/menubar-guide.png")
renderSetupFlow(outPath: "\(cfg.outputDir)/setup-flow.png")
