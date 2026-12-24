// swift Logo/render.swift — rasterises the SVGs into the asset catalog.
import AppKit
for (src, dst, opaque) in [("Logo/icon.svg", "Sources/Assets.xcassets/AppIcon.appiconset/icon.png", true), ("Logo/logo.svg", "Sources/Assets.xcassets/Logo.imageset/logo.png", false)] {
    let img = NSImage(contentsOfFile: src)!
    let c = CGContext(data: nil, width: 1024, height: 1024, bitsPerComponent: 8, bytesPerRow: 0, space: CGColorSpace(name: CGColorSpace.sRGB)!,
                      bitmapInfo: (opaque ? CGImageAlphaInfo.noneSkipLast : .premultipliedLast).rawValue)!
    NSGraphicsContext.current = NSGraphicsContext(cgContext: c, flipped: false)
    img.draw(in: NSRect(x: 0, y: 0, width: 1024, height: 1024))
    try! NSBitmapImageRep(cgImage: c.makeImage()!).representation(using: .png, properties: [:])!.write(to: URL(fileURLWithPath: dst))
}
