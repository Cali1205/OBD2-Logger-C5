import SwiftUI

@main
struct OBD2LoggerApp: App {
    @State private var link = LoggerLink()

    var body: some Scene {
        WindowGroup {
            RootView()
                .environment(link)
        }
    }
}
