// Draws the app's icon, a panel with six buttons:  swift icon.swift <folder.iconset>
import AppKit
let out = URL(fileURLWithPath: CommandLine.arguments[1])
let colors: [NSColor] = [.systemOrange, .systemPurple, .systemBlue, .systemTeal, .systemGreen, .systemRed]
for (size, name) in [(16, "16x16"), (32, "16x16@2x"), (32, "32x32"), (64, "32x32@2x"), (128, "128x128"), (256, "128x128@2x"), (256, "256x256"), (512, "256x256@2x"), (512, "512x512"), (1024, "512x512@2x")] {
    let s = CGFloat(size)
    let rep = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: size, pixelsHigh: size, bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true,
                               isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
    NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: rep)
    NSColor(calibratedWhite: 0.11, alpha: 1).setFill()
    NSBezierPath(roundedRect: NSRect(x: s * 0.1, y: s * 0.1, width: s * 0.8, height: s * 0.8), xRadius: s * 0.18, yRadius: s * 0.18).fill()
    for (n, color) in colors.enumerated() {
        color.setFill()
        let x = s * (0.2 + 0.21 * CGFloat(n % 3)), y = s * (n < 3 ? 0.52 : 0.26)
        NSBezierPath(roundedRect: NSRect(x: x, y: y, width: s * 0.18, height: s * 0.22), xRadius: s * 0.04, yRadius: s * 0.04).fill()
    }
    try! rep.representation(using: .png, properties: [:])!.write(to: out.appendingPathComponent("icon_\(name).png"))
}
