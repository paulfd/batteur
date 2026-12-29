import Foundation

@main
struct SFZImportTests {
    static func main() throws {
        let fm = FileManager.default
        let root = fm.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        let folder = root.appendingPathComponent("Drum Kit")
        let nested = folder.appendingPathComponent("Instruments")
        try fm.createDirectory(at: nested, withIntermediateDirectories: true)
        defer { try? fm.removeItem(at: root) }

        let sfz = nested.appendingPathComponent("Test.SFZ")
        let sample = folder.appendingPathComponent("Hit one.wav")
        let data = Data("fixture".utf8)
        try data.write(to: sfz)
        try data.write(to: sample)
        try data.write(to: folder.appendingPathComponent("Other.sfz"))
        let source = SFZSource(url: folder, isFolder: true)
        let files = try source.withAccess { try source.instruments() }
        precondition(files == ["Instruments/Test.SFZ", "Other.sfz"], "Unexpected files: \(files)")

        let job = SFZImport(source: source, file: files[0])
        let kit = try job.run { job.copyFile(files[0]) && job.copyFile("Hit one.wav") }
        defer { try? fm.removeItem(at: kit.directory) }
        precondition(kit.name == "Test")
        try fm.removeItem(at: sample)
        let saved = try JSONDecoder().decode(ImportedKit.self, from: JSONEncoder().encode(kit))
        let copy = try Data(contentsOf: saved.directory.appendingPathComponent("Hit one.wav"))
        precondition(copy == data)
        precondition(!fm.fileExists(atPath: kit.directory.appendingPathComponent("Other.sfz").path))

        let single = SFZSource(url: sfz, isFolder: false)
        let one = SFZImport(source: single, file: sfz.lastPathComponent)
        do {
            _ = try one.run { one.copyFile(one.kit.file) && one.copyFile("sample.wav") }
            fatalError("Single file granted access to a sibling")
        } catch {
            precondition(error.localizedDescription.contains("Import SFZ Folder"), error.localizedDescription)
            precondition(!fm.fileExists(atPath: one.kit.directory.path))
        }

        let outside = root.appendingPathComponent("outside.wav")
        try data.write(to: outside)
        try fm.createSymbolicLink(at: folder.appendingPathComponent("link"), withDestinationURL: root)
        for path in ["../outside.wav", "link/outside.wav"] {
            let unsafe = SFZImport(source: source, file: files[0])
            precondition(!unsafe.copyFile(path), "Unexpectedly copied \(path)")
        }
        print("SFZ import tests passed")
    }
}
