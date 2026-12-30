import Foundation

// Coordinate only the bundled kits directory. Foundation snapshots a folder as
// a ZIP for the duration of the read accessor. No upload or staging copy is needed.
func builtInKitArchive(resourceRoot: URL) throws -> Data {
    let folder = resourceRoot.appendingPathComponent("kits", isDirectory: true)
    for name in ["README.md", "LICENSE-AVL-Drumkits.txt"] {
        guard FileManager.default.isReadableFile(atPath: folder.appendingPathComponent(name).path) else {
            throw CocoaError(.fileReadNoSuchFile)
        }
    }
    var error: NSError?
    var archive: Result<Data, Error>?
    NSFileCoordinator().coordinate(readingItemAt: folder, options: .forUploading, error: &error) { snapshot in
        archive = Result { try Data(contentsOf: snapshot) }
    }
    if let error { throw error }
    guard let archive else { throw CocoaError(.fileReadUnknown) }
    return try archive.get()
}

struct ImportedKit: Identifiable, Codable {
    let id: UUID
    let file: String
    var name: String { URL(fileURLWithPath: file).deletingPathExtension().lastPathComponent }
    var directory: URL {
        FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
            .appendingPathComponent("Kits").appendingPathComponent(id.uuidString)
    }
}

struct SFZSource {
    let url: URL
    let isFolder: Bool

    func withAccess<T>(_ body: () throws -> T) rethrows -> T {
        let scoped = url.startAccessingSecurityScopedResource()
        defer { if scoped { url.stopAccessingSecurityScopedResource() } }
        return try body()
    }

    // List names only. A folder may hold multiple instruments sharing samples.
    func instruments() throws -> [String] {
        if !isFolder {
            guard url.pathExtension.lowercased() == "sfz" else { throw ImportError("Choose an SFZ file.") }
            return [url.lastPathComponent]
        }
        let keys: [URLResourceKey] = [.isSymbolicLinkKey, .isDirectoryKey]
        var failure: Error?
        guard let items = FileManager.default.enumerator(at: url, includingPropertiesForKeys: keys,
                options: [.skipsHiddenFiles, .skipsPackageDescendants], errorHandler: { _, error in
                    failure = error
                    return false
                }) else { throw ImportError("Couldn’t open the selected folder.") }
        var names: [String] = []
        for case let item as URL in items where item.pathExtension.lowercased() == "sfz" {
            let values = try item.resourceValues(forKeys: Set(keys))
            if values.isSymbolicLink != true && values.isDirectory != true {
                // File providers can return a different absolute prefix for descendants.
                names.append(item.pathComponents.suffix(items.level).joined(separator: "/"))
            }
        }
        if let failure { throw failure }
        guard !names.isEmpty else { throw ImportError("No SFZ files found. Choose an unzipped kit folder.") }
        return names.sorted { $0.localizedStandardCompare($1) == .orderedAscending }
    }
}

struct InstrumentChoices: Identifiable {
    let source: SFZSource
    let files: [String]
    var id: URL { source.url }
}

struct ImportError: LocalizedError {
    let errorDescription: String?
    init(_ message: String) { errorDescription = message }
}

// Used only during a synchronous sfizz load on the serial loader queue.
final class SFZImport {
    let source: SFZSource
    let kit: ImportedKit
    private var failure: Error?

    init(source: SFZSource, file: String) {
        self.source = source
        kit = ImportedKit(id: UUID(), file: file)
    }

    func run(load: () -> Bool) throws -> ImportedKit {
        try source.withAccess {
            guard load() else {
                try? FileManager.default.removeItem(at: kit.directory)
                throw failure ?? ImportError("Couldn’t load \(kit.file). Check that the SFZ has playable regions and all its samples.")
            }
            return kit
        }
    }

    // The engine supplies normalized relative names. Never widen a single-file
    // grant or follow a link to a file outside the folder picked in Files.
    func copyFile(_ path: String) -> Bool {
        guard failure == nil else { return false }
        do {
            let input: URL
            if source.isFolder {
                input = source.url.appendingPathComponent(path)
                guard !path.hasPrefix("/"), !path.split(separator: "/").contains(".."),
                      input.resolvingSymlinksInPath().pathComponents.starts(with:
                        source.url.resolvingSymlinksInPath().pathComponents) else {
                    throw ImportError("Choose a folder containing all the kit’s files.")
                }
            } else {
                guard path == source.url.lastPathComponent else {
                    throw ImportError("This SFZ needs \(path). Use Import SFZ Folder and choose the folder containing the SFZ and its samples.")
                }
                input = source.url
            }
            // Coordinate each referenced file so iCloud Drive and other Files
            // providers can download it before we read the contents.
            var coordinationError: NSError?
            var result: Result<Void, Error>?
            NSFileCoordinator().coordinate(readingItemAt: input, options: [], error: &coordinationError) { url in
                result = Result {
                    let values = try url.resourceValues(forKeys: [.isRegularFileKey, .isSymbolicLinkKey])
                    guard values.isRegularFile == true, values.isSymbolicLink != true else {
                        throw ImportError("Expected a regular file.")
                    }
                    let destination = kit.directory.appendingPathComponent(path)
                    try FileManager.default.createDirectory(at: destination.deletingLastPathComponent(),
                                                            withIntermediateDirectories: true)
                    try FileManager.default.copyItem(at: url, to: destination)
                }
            }
            if let coordinationError { throw coordinationError }
            guard let result else { throw ImportError("The file is unavailable.") }
            try result.get()
            return true
        } catch {
            failure = ImportError("Couldn’t import \(path). \(error.localizedDescription)")
            return false
        }
    }
}
