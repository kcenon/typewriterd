#!/usr/bin/env swift
import AppKit
import Foundation

let args = CommandLine.arguments
let outPath = args.count > 1 ? args[1] : "AppIcon.png"

let size: CGFloat = 1024.0
let inset: CGFloat = 96.0
let canvasRect = NSRect(x: inset, y: inset, width: size - inset * 2.0, height: size - inset * 2.0)
let cornerRadius: CGFloat = 186.0

guard let rep = NSBitmapImageRep(
    bitmapDataPlanes: nil,
    pixelsWide: Int(size),
    pixelsHigh: Int(size),
    bitsPerSample: 8,
    samplesPerPixel: 4,
    hasAlpha: true,
    isPlanar: false,
    colorSpaceName: .deviceRGB,
    bytesPerRow: 0,
    bitsPerPixel: 0
) else {
    fputs("Failed to allocate bitmap representation\n", stderr)
    exit(1)
}

func color(_ hex: UInt32, alpha: CGFloat = 1.0) -> NSColor {
    let r = CGFloat((hex >> 16) & 0xFF) / 255.0
    let g = CGFloat((hex >> 8) & 0xFF) / 255.0
    let b = CGFloat(hex & 0xFF) / 255.0
    return NSColor(calibratedRed: r, green: g, blue: b, alpha: alpha)
}

NSGraphicsContext.saveGraphicsState()
let nsCtx = NSGraphicsContext(bitmapImageRep: rep)
NSGraphicsContext.current = nsCtx

NSColor.clear.setFill()
NSRect(x: 0, y: 0, width: size, height: size).fill()

if let cg = nsCtx?.cgContext {
    let squircle = NSBezierPath(roundedRect: canvasRect, xRadius: cornerRadius, yRadius: cornerRadius)

    // 1. Drop shadow behind app squircle
    cg.saveGState()
    let shadow = NSShadow()
    shadow.shadowOffset = NSSize(width: 0, height: -14)
    shadow.shadowBlurRadius = 28
    shadow.shadowColor = NSColor(white: 0.0, alpha: 0.42)
    shadow.set()
    color(0x16191F).setFill()
    squircle.fill()
    cg.restoreGState()

    // 2. Clip to squircle and paint anodized graphite background
    cg.saveGState()
    squircle.addClip()

    let bgGrad = NSGradient(colors: [color(0x323845), color(0x1E222B), color(0x12151B)])
    bgGrad?.draw(in: canvasRect, angle: -55.0)

    // Subtle warm radial glow behind acoustic arcs
    let amberGlow = NSGradient(colors: [
        color(0xFF9E44, alpha: 0.22),
        color(0xFF9E44, alpha: 0.06),
        color(0xFF9E44, alpha: 0.00)
    ])
    amberGlow?.draw(fromCenter: NSPoint(x: 710, y: 715), radius: 0,
                    toCenter: NSPoint(x: 710, y: 715), radius: 340, options: [])

    // 3. Sculpted IBM Model M keycap (slightly lower-left to balance waves)
    let keyRect = NSRect(x: 228, y: 212, width: 492, height: 492)
    let keyOuterPath = NSBezierPath(roundedRect: keyRect, xRadius: 70, yRadius: 70)

    // Keycap ground contact shadow
    cg.saveGState()
    let keyShadow = NSShadow()
    keyShadow.shadowOffset = NSSize(width: 0, height: -24)
    keyShadow.shadowBlurRadius = 36
    keyShadow.shadowColor = NSColor(white: 0.0, alpha: 0.62)
    keyShadow.set()
    color(0x8D877C).setFill()
    keyOuterPath.fill()
    cg.restoreGState()

    // Keycap tapered pebble-gray PBT skirt
    cg.saveGState()
    keyOuterPath.addClip()
    let skirtGrad = NSGradient(colors: [color(0xD8D2C6), color(0xB5AFA3), color(0x888276)])
    skirtGrad?.draw(in: keyRect, angle: -55.0)

    // Subtle darker front-bottom skirt lip
    let lipRect = NSRect(x: keyRect.minX, y: keyRect.minY, width: keyRect.width, height: 84)
    let lipGrad = NSGradient(colors: [color(0x6D675C, alpha: 0.55), color(0x888276, alpha: 0.0)])
    lipGrad?.draw(in: lipRect, angle: 90.0)
    cg.restoreGState()

    // Inner sculpted keycap top dish (shifted upward for front-skirt perspective)
    let dishRect = NSRect(x: keyRect.minX + 56, y: keyRect.minY + 86, width: 380, height: 356)
    let dishPath = NSBezierPath(roundedRect: dishRect, xRadius: 46, yRadius: 46)

    cg.saveGState()
    let dishShadow = NSShadow()
    dishShadow.shadowOffset = NSSize(width: 0, height: -6)
    dishShadow.shadowBlurRadius = 12
    dishShadow.shadowColor = NSColor(white: 0.0, alpha: 0.16)
    dishShadow.set()
    color(0xEAE4D7).setFill()
    dishPath.fill()
    cg.restoreGState()

    cg.saveGState()
    dishPath.addClip()
    let dishGrad = NSGradient(colors: [color(0xF6F2E9), color(0xE8E2D4), color(0xD4CEC0)])
    dishGrad?.draw(in: dishRect, angle: -65.0)

    // Cylindrical concave center highlight across keycap face
    let dishCyl = NSGradient(colors: [
        color(0x000000, alpha: 0.07),
        color(0xFFFFFF, alpha: 0.16),
        color(0x000000, alpha: 0.09)
    ])
    dishCyl?.draw(in: dishRect, angle: 0.0)
    cg.restoreGState()

    // Crisp rim highlight on dish edge
    cg.saveGState()
    dishPath.lineWidth = 3.0
    color(0xFFFFFF, alpha: 0.65).setStroke()
    dishPath.stroke()
    cg.restoreGState()

    // 4. Iconic Buckling Spring emblem centered on keycap dish
    let cx = dishRect.midX
    let cy = dishRect.midY
    let springColor = color(0x282D37)

    // Top actuator bar + bottom base plate + coiled buckling spring in single unified pass
    let springGlyph = NSBezierPath()
    springGlyph.lineCapStyle = .round
    springGlyph.lineJoinStyle = .round
    springGlyph.lineWidth = 20.0
    springGlyph.move(to: NSPoint(x: cx - 56, y: cy + 88))
    springGlyph.line(to: NSPoint(x: cx + 56, y: cy + 88))
    springGlyph.move(to: NSPoint(x: cx - 68, y: cy - 88))
    springGlyph.line(to: NSPoint(x: cx + 68, y: cy - 88))

    springGlyph.move(to: NSPoint(x: cx, y: cy + 84))
    springGlyph.line(to: NSPoint(x: cx + 44, y: cy + 56))
    springGlyph.line(to: NSPoint(x: cx - 52, y: cy + 20))
    springGlyph.line(to: NSPoint(x: cx + 60, y: cy - 16))
    springGlyph.line(to: NSPoint(x: cx - 44, y: cy - 54))
    springGlyph.line(to: NSPoint(x: cx, y: cy - 84))

    cg.saveGState()
    let emboss = NSShadow()
    emboss.shadowOffset = NSSize(width: 0, height: -2)
    emboss.shadowBlurRadius = 2
    emboss.shadowColor = NSColor(white: 1.0, alpha: 0.55)
    emboss.set()
    springColor.setStroke()
    springGlyph.stroke()
    cg.restoreGState()

    // 5. Crisp warm amber acoustic wave arcs at upper-right
    let waveOrigin = NSPoint(x: 642, y: 632)
    let waveSpecs: [(CGFloat, CGFloat, UInt32)] = [
        (100.0, 24.0, 0xFFB35C),
        (156.0, 22.0, 0xFF9142),
        (212.0, 19.0, 0xFF7B39)
    ]
    for (radius, width, hex) in waveSpecs {
        let arc = NSBezierPath()
        arc.appendArc(withCenter: waveOrigin, radius: radius, startAngle: 8.0, endAngle: 82.0)
        arc.lineWidth = width
        arc.lineCapStyle = .round

        cg.saveGState()
        let glow = NSShadow()
        glow.shadowOffset = .zero
        glow.shadowBlurRadius = 18
        glow.shadowColor = color(hex, alpha: 0.45)
        glow.set()
        color(hex).setStroke()
        arc.stroke()
        cg.restoreGState()
    }

    // 6. Specular inner border around squircle
    let rimPath = NSBezierPath(
        roundedRect: canvasRect.insetBy(dx: 1.5, dy: 1.5),
        xRadius: cornerRadius - 1.5,
        yRadius: cornerRadius - 1.5
    )
    rimPath.lineWidth = 3.0
    color(0xFFFFFF, alpha: 0.14).setStroke()
    rimPath.stroke()

    cg.restoreGState()
}

NSGraphicsContext.restoreGraphicsState()

guard let pngData = rep.representation(using: .png, properties: [:]) else {
    fputs("Failed to encode PNG\n", stderr)
    exit(1)
}
try pngData.write(to: URL(fileURLWithPath: outPath))
