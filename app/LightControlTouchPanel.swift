// Light Control Touch Panel: a small window for the helper, opened beside Lightkey when the panels are needed. It asks which
// project the buttons come from, remembers the ones used before, and runs helper/helper.py while it is open. Nothing starts at login.
import AppKit
import SwiftUI
import UniformTypeIdentifiers

let folder = FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("Library/Application Support/LightkeyPanel")
let configFile = folder.appendingPathComponent("config.json")
let oldAgent = FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("Library/LaunchAgents/com.lightkeypanel.helper.plist")

/// A line from the helper (helper.py, TellTheApp).
struct News: Decodable, Equatable {
    struct Button: Decodable, Equatable, Identifiable { let id: String; let label: String; let color: String }
    var lightkey = false
    var panels: [String] = []
    var wifi = 0
    var project = ""
    var problem = ""
    var lit: [String] = []
    var buttons: [Button] = []
}

/// Whole lines out of what arrives in pieces. Only the pipe's own reader uses it, one piece at a time.
final class Lines: @unchecked Sendable {
    private var rest = Data()
    func add(_ more: Data) -> [Data] {
        rest.append(more)
        var whole: [Data] = []
        while let end = rest.firstIndex(of: 10) {
            whole.append(Data(rest[..<end]))
            rest = Data(rest[(end + 1)...])
        }
        return whole
    }
}

@discardableResult func run(_ program: String, _ arguments: [String]) -> (code: Int32, said: String) {
    let process = Process(), pipe = Pipe()
    process.executableURL = URL(fileURLWithPath: program)
    process.arguments = arguments
    process.standardOutput = pipe
    process.standardError = FileHandle.nullDevice
    do { try process.run() } catch { return (-1, "") }
    let said = pipe.fileHandleForReading.readDataToEndOfFile()
    process.waitUntilExit()
    return (process.terminationStatus, String(decoding: said, as: UTF8.self).trimmingCharacters(in: .whitespacesAndNewlines))
}

@MainActor final class Helper: ObservableObject {
    @Published var project: URL?
    @Published var recent: [URL] = []
    @Published var news: News?
    @Published var trouble: String?
    @Published var note: String?
    /// LightUsher drives the panels itself: only one program can hold a USB panel.
    @Published var lightUsher = false

    private var process: Process?
    private var startedAt = Date.distantPast

    init() {
        recent = (UserDefaults.standard.stringArray(forKey: "recent") ?? []).map { URL(fileURLWithPath: $0) }
        retireOldHelper()
        if UserDefaults.standard.bool(forKey: "openLast"), let last = recent.first, exists(last) { open(last) }
        Timer.scheduledTimer(withTimeInterval: 1.5, repeats: true) { _ in Task { @MainActor in self.tend() } }
    }

    func exists(_ url: URL) -> Bool { FileManager.default.fileExists(atPath: url.path) }

    /// The helper that started at every login is replaced by this app. Its settings are used on.
    private func retireOldHelper() {
        guard exists(oldAgent) else { return }
        run("/bin/launchctl", ["bootout", "gui/\(getuid())/com.lightkeypanel.helper"])
        try? FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        let kept = folder.appendingPathComponent("helper-at-login.plist")
        try? FileManager.default.removeItem(at: kept)
        do {
            try FileManager.default.moveItem(at: oldAgent, to: kept)
            note = "The helper that started by itself at login is turned off. The panels now work while this app is open."
        } catch {
            note = "The helper that starts at login could not be turned off: \(error.localizedDescription)"
        }
    }

    func choose() {
        let panel = NSOpenPanel()
        panel.message = "Choose the Lightkey project the buttons come from. It is only read, never changed."
        panel.prompt = "Use This Project"
        if let kind = UTType(filenameExtension: "lightkeyproj") { panel.allowedContentTypes = [kind] }
        panel.directoryURL = (project ?? recent.first)?.deletingLastPathComponent()
        if panel.runModal() == .OK, let url = panel.url { open(url) }
    }

    func open(_ url: URL) {
        guard exists(url) else {
            trouble = "\(url.lastPathComponent) is not there any more."
            return
        }
        do { try settle(on: url) } catch {
            trouble = "The settings could not be saved: \(error.localizedDescription)"
            return
        }
        trouble = nil
        project = url
        recent = [url] + recent.filter { $0.path != url.path }.prefix(9)
        saveRecent()
        news = nil
        stop()
        tend()
    }

    func forget(_ url: URL) {
        recent.removeAll { $0.path == url.path }
        saveRecent()
    }

    private func saveRecent() { UserDefaults.standard.set(recent.map(\.path), forKey: "recent") }

    /// Writes the choice in config.json and keeps everything else that is there. A list of buttons written by hand stays beside it.
    private func settle(on url: URL) throws {
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        var settings: [String: Any] = ["title": "Lighting", "brightness": 60]
        if let old = try? Data(contentsOf: configFile) {
            if let read = try? JSONSerialization.jsonObject(with: old) as? [String: Any] { settings = read }
            let kept = folder.appendingPathComponent("config-before-lightkey.json")
            if settings["buttons"] as? String != "lightkey", !exists(kept) { try old.write(to: kept) }
        }
        settings["buttons"] = "lightkey"
        settings["lightkey_project"] = url.path
        try JSONSerialization.data(withJSONObject: settings, options: [.prettyPrinted, .sortedKeys, .withoutEscapingSlashes]).write(to: configFile, options: .atomic)
    }

    /// Keeps the helper running while a project is chosen and LightUsher is not open.
    func tend() {
        let other = !NSRunningApplication.runningApplications(withBundleIdentifier: "com.houselights.desktop").isEmpty
        if other != lightUsher { lightUsher = other }
        if other || project == nil {
            stop()
        } else if process == nil, Date().timeIntervalSince(startedAt) > 4 {
            start()
        }
    }

    private func start() {
        startedAt = Date()
        guard let files = Bundle.main.resourceURL?.appendingPathComponent("helper") else { return }
        let python = run("/bin/bash", [files.appendingPathComponent("find-python.sh").path])
        guard python.code == 0 else {
            trouble = "This Mac has no Python 3 yet. Get it from python.org/downloads/macos, install it, and open this app again."
            return
        }
        let helper = Process(), out = Pipe()
        helper.executableURL = URL(fileURLWithPath: python.said)
        helper.arguments = [files.appendingPathComponent("helper.py").path, "--app", "--config", configFile.path]
        helper.environment = ProcessInfo.processInfo.environment.merging(["PYTHONDONTWRITEBYTECODE": "1"]) { $1 }
        helper.standardOutput = out
        helper.standardError = FileHandle.nullDevice
        let lines = Lines()
        out.fileHandleForReading.readabilityHandler = { handle in
            let more = handle.availableData
            if more.isEmpty { handle.readabilityHandler = nil; return }
            for line in lines.add(more) {
                if let news = try? JSONDecoder().decode(News.self, from: line) {
                    Task { @MainActor in if self.process === helper { self.news = news; self.trouble = nil } }
                }
            }
        }
        helper.terminationHandler = { ended in
            Task { @MainActor in
                guard self.process === ended else { return }
                self.process = nil
                self.news = nil
                self.trouble = "The helper stopped and is being started again. What happened is in Library/Logs/LightkeyPanel/helper.log."
            }
        }
        do {
            try helper.run()
            process = helper
        } catch { trouble = "The helper could not be started: \(error.localizedDescription)" }
    }

    func stop() {
        guard let running = process else { return }
        process = nil
        news = nil
        startedAt = .distantPast
        running.terminate()
        running.waitUntilExit()
    }
}

extension Color {
    init(hex: String) {
        let n = UInt32(hex, radix: 16) ?? 0x8A93A0
        self.init(red: Double(n >> 16 & 255) / 255, green: Double(n >> 8 & 255) / 255, blue: Double(n & 255) / 255)
    }
}

struct Row: View {
    let good: Bool?
    let text: String
    var body: some View {
        HStack(alignment: .firstTextBaseline, spacing: 8) {
            Image(systemName: good == nil ? "circle.dotted" : good! ? "checkmark.circle.fill" : "exclamationmark.triangle.fill")
                .foregroundColor(good == nil ? .secondary : good! ? .green : .orange)
            Text(text).fixedSize(horizontal: false, vertical: true)
        }
    }
}

struct Window: View {
    @ObservedObject var helper: Helper
    @AppStorage("openLast") var openLast = false

    var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            if let project = helper.project { using(project) } else {
                Text("Which project is open in Lightkey?").font(.title2.bold())
                Text("The panel's buttons will be the cues on its Live page.").foregroundColor(.secondary)
            }
            if let trouble = helper.trouble { Row(good: false, text: trouble) }
            if let note = helper.note { Row(good: true, text: note) }
            Divider()
            HStack {
                Text(helper.project == nil ? "Recently opened" : "Change project").font(.headline)
                Spacer()
                Button("Open Project…") { helper.choose() }.keyboardShortcut("o")
            }
            if helper.recent.isEmpty {
                Text("None yet. Press Open Project… and choose the project file.").foregroundColor(.secondary)
            } else {
                ScrollView { VStack(spacing: 2) { ForEach(helper.recent, id: \.path, content: line) } }
                    .frame(height: CGFloat(min(helper.recent.count, 5)) * 46)
            }
            Toggle("Open the last project when this app opens", isOn: $openLast)
        }
        .padding(20)
        .frame(width: 460)
    }

    private func line(_ url: URL) -> some View {
        let there = helper.exists(url), now = helper.project?.path == url.path
        return HStack {
            Button { helper.open(url) } label: {
                HStack(spacing: 10) {
                    Image(systemName: now ? "checkmark" : "lightbulb").frame(width: 18).foregroundColor(now ? .accentColor : .secondary)
                    VStack(alignment: .leading, spacing: 1) {
                        Text(url.deletingPathExtension().lastPathComponent).fontWeight(now ? .semibold : .regular)
                        Text(there ? (url.deletingLastPathComponent().path as NSString).abbreviatingWithTildeInPath : "Not there any more")
                            .font(.caption).foregroundColor(.secondary).lineLimit(1).truncationMode(.middle)
                    }
                    Spacer()
                }.contentShape(Rectangle())
            }.buttonStyle(.plain).disabled(!there)
            Button { helper.forget(url) } label: { Image(systemName: "xmark") }
                .buttonStyle(.plain).foregroundColor(.secondary).help("Take it off this list. The project file stays.")
                .accessibilityLabel("Take \(url.lastPathComponent) off this list")
        }
        .padding(.vertical, 5).padding(.horizontal, 8)
        .background(RoundedRectangle(cornerRadius: 6).fill(now ? Color.accentColor.opacity(0.12) : .clear))
    }

    @ViewBuilder private func using(_ project: URL) -> some View {
        Text(project.deletingPathExtension().lastPathComponent).font(.title2.bold())
        if helper.lightUsher {
            Row(good: nil, text: "LightUsher is open and has the panels. Quit it to use them with Lightkey.")
        } else if let news = helper.news {
            if !news.problem.isEmpty { Row(good: false, text: news.problem) }
            Row(good: news.lightkey, text: news.lightkey ? "Lightkey is listening" : "Lightkey is not listening: open it, and tick Settings › External Control › Enable OSC")
            if news.panels.isEmpty && news.wifi == 0 {
                Row(good: false, text: "No panel yet: plug one into this Mac by USB")
            } else {
                Row(good: true, text: [news.panels.isEmpty ? nil : "\(news.panels.count) panel\(news.panels.count == 1 ? "" : "s") on USB",
                                       news.wifi == 0 ? nil : "\(news.wifi) on Wi-Fi"].compactMap { $0 }.joined(separator: ", "))
            }
            LazyVGrid(columns: Array(repeating: GridItem(.flexible(), spacing: 6), count: 4), spacing: 6) {
                ForEach(news.buttons) { button in
                    Text(button.label).font(.caption.weight(.semibold)).lineLimit(2).multilineTextAlignment(.center)
                        .frame(maxWidth: .infinity, minHeight: 38).padding(.horizontal, 4)
                        .overlay(alignment: .bottom) { Rectangle().fill(Color(hex: button.color)).frame(height: 3) }
                        .background(Color.primary.opacity(news.lit.contains(button.id) ? 0.2 : 0.07)).cornerRadius(6)
                }
            }
            Text("Change a cue in Lightkey and save the project: the panel follows a few seconds later.").font(.caption).foregroundColor(.secondary)
        } else if helper.trouble == nil {
            Row(good: nil, text: "Starting…")
        }
    }
}

final class Delegate: NSObject, NSApplicationDelegate {
    var helper: Helper!
    func applicationShouldHandleReopen(_ app: NSApplication, hasVisibleWindows: Bool) -> Bool { true }
    /// Closing the window keeps the panels working; quitting stops them.
    func applicationShouldTerminateAfterLastWindowClosed(_ app: NSApplication) -> Bool { false }
    func applicationWillTerminate(_ notification: Notification) { MainActor.assumeIsolated { helper.stop() } }
}

@main struct PanelApp: App {
    @NSApplicationDelegateAdaptor(Delegate.self) var delegate
    @StateObject var helper = Helper()
    var body: some Scene {
        WindowGroup("Light Control Touch Panel") {
            Window(helper: helper).onAppear { delegate.helper = helper }
        }
        .windowResizability(.contentSize)
        .commands {
            CommandGroup(replacing: .newItem) { Button("Open Project…") { helper.choose() }.keyboardShortcut("o") }
        }
    }
}
