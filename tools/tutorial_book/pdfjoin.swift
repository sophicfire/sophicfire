// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The books' PDFs joined (make_books.py runs this with macOS's own swift; PDFKit and Core Graphics only).
//
//   swiftc pdfjoin.swift -o pdfjoin
//   pdfjoin scan A.pdf B.pdf ...     one JSON line a file: {"pages": n, "sections": {"1": page, ...}} (page from 0; a
//                                    section is found by the link make_books.py puts on its heading, SECTION/<k>)
//   pdfjoin join SPEC.json OUT.pdf   SPEC: {"title", "author", "files": [{"path", "number": true|false}],
//                                    "outline": [{"title", "page", "children": [{"title", "page"}]}]}, pages from 1.
//                                    Every page keeps its drawing; a link to PAGE/<n> becomes a jump to page n.
import AppKit
import PDFKit

let sectionLink = "https://book.invalid/s/", pageLink = "https://book.invalid/p/"
let args = CommandLine.arguments
func fail(_ s: String) -> Never { FileHandle.standardError.write((s + "\n").data(using: .utf8)!); exit(1) }
func open(_ p: String) -> PDFDocument {
    guard let d = PDFDocument(url: URL(fileURLWithPath: p)) else { fail("cannot read \(p)") }
    return d
}
func link(_ a: PDFAnnotation) -> String? { (a.url ?? (a.action as? PDFActionURL)?.url)?.absoluteString }

guard args.count > 2 else { fail("usage: pdfjoin scan FILES | join SPEC OUT") }
if args[1] == "scan" {
    for p in args.dropFirst(2) {
        let d = open(p)
        var sections: [String: Int] = [:]
        for i in 0..<d.pageCount {
            for a in d.page(at: i)!.annotations {
                if let u = link(a), u.hasPrefix(sectionLink) {
                    let k = String(u.dropFirst(sectionLink.count))
                    if sections[k] == nil { sections[k] = i }
                }
            }
        }
        print(String(data: try JSONSerialization.data(withJSONObject: ["pages": d.pageCount, "sections": sections]), encoding: .utf8)!)
    }
    exit(0)
}
guard args[1] == "join", args.count == 4 else { fail("usage: pdfjoin join SPEC OUT") }
let spec = try JSONSerialization.jsonObject(with: Data(contentsOf: URL(fileURLWithPath: args[2]))) as! [String: Any]
let info = [kCGPDFContextTitle: spec["title"] as! String, kCGPDFContextAuthor: spec["author"] as! String] as CFDictionary
var box = CGRect(x: 0, y: 0, width: 595, height: 842)
guard let c = CGContext(URL(fileURLWithPath: args[3]) as CFURL, mediaBox: &box, info) else { fail("cannot write \(args[3])") }
let font = NSFont(name: "Avenir Next", size: 8) ?? NSFont.systemFont(ofSize: 8)
let grey = NSColor(srgbRed: 0x8a / 255.0, green: 0x8f / 255.0, blue: 0x96 / 255.0, alpha: 1)
var n = 0
for f in spec["files"] as! [[String: Any]] {
    let d = open(f["path"] as! String)
    for i in 0..<d.pageCount {
        n += 1
        let page = d.page(at: i)!
        var media = page.bounds(for: .mediaBox)
        c.beginPage(mediaBox: &media)
        c.addDestination("p\(n)" as CFString, at: CGPoint(x: 0, y: media.maxY))
        c.drawPDFPage(page.pageRef!)
        if f["number"] as! Bool {
            let line = CTLineCreateWithAttributedString(NSAttributedString(string: "\(n)", attributes: [.font: font, .foregroundColor: grey]))
            let w = CTLineGetTypographicBounds(line, nil, nil, nil)
            c.textMatrix = .identity
            c.textPosition = CGPoint(x: media.midX - w / 2, y: 32)
            CTLineDraw(line, c)
        }
        for a in page.annotations {
            guard let u = link(a), !u.hasPrefix(sectionLink) else { continue }
            if u.hasPrefix(pageLink) { c.setDestination("p" + u.dropFirst(pageLink.count) as CFString, for: a.bounds) }
            else if let url = URL(string: u), url.scheme != "file" { c.setURL(url as CFURL, for: a.bounds) }
        }
        c.endPage()
    }
}
c.closePDF()
// The bookmarks, by page: PDFKit writes them into the finished file.
let out = open(args[3]), root = PDFOutline()
func add(_ items: [[String: Any]], to parent: PDFOutline) {
    for (i, e) in items.enumerated() {
        let o = PDFOutline(), pg = out.page(at: (e["page"] as! Int) - 1)!
        o.label = (e["title"] as! String)
        o.destination = PDFDestination(page: pg, at: CGPoint(x: 0, y: pg.bounds(for: .mediaBox).maxY))
        o.isOpen = false
        parent.insertChild(o, at: i)
        add(e["children"] as? [[String: Any]] ?? [], to: o)
    }
}
add(spec["outline"] as! [[String: Any]], to: root)
out.outlineRoot = root
let tmp = args[3] + ".tmp"
guard out.write(to: URL(fileURLWithPath: tmp)) else { fail("cannot write the bookmarks") }
_ = try FileManager.default.replaceItemAt(URL(fileURLWithPath: args[3]), withItemAt: URL(fileURLWithPath: tmp))
print("\(n) pages")
