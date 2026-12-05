import SwiftUI
import AppKit
import CoastrUI

final class AppDelegate: NSObject, NSApplicationDelegate {
    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }
}

struct CoastrCommands: Commands {
    @FocusedObject var model: AppModel?
    var body: some Commands {
        CommandGroup(after: .appInfo) {
            Button("Check for Updates...") {
                model?.checkForUpdatesManual()
            }
            .disabled(model == nil)
        }
    }
}

struct CoastrApp: App {
    @NSApplicationDelegateAdaptor(AppDelegate.self) var delegate
    var body: some Scene {
        WindowGroup("Coastr") {
            ContentView()
                .frame(minWidth: 860, minHeight: 600)
        }
        .commands { CoastrCommands() }
    }
}

NSApplication.shared.setActivationPolicy(.regular)
NSApplication.shared.activate(ignoringOtherApps: true)
CoastrApp.main()
