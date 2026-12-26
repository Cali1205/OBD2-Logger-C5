import SwiftUI

/// Configures forwarding logger uploads over this iPhone's internet while driving.
struct PhoneUploadView: View {
    @Environment(LoggerLink.self) private var link
    @State private var influxToken = ""
    @State private var joltToken = ""

    private var upload: PhoneUploader { link.phoneUpload }

    var body: some View {
        Form {
            ConnectionBanner().bannerRow()
            Section {
                Toggle("Upload through this iPhone", isOn: Binding(
                    get: { upload.enabled },
                    set: { upload.enabled = $0 }
                ))
            } footer: {
                Text("While driving, the logger sends its uploads through this iPhone over mobile data. The app may stay in the background, but do not swipe it away. After parking, the logger uses WiFi as before. Tokens are asked for again here because the logger never gives them away. Needs logger firmware 1.3.2 or newer.")
            }
            serverSection(.influx, token: $influxToken)
            serverSection(.jolt, token: $joltToken)
        }
        .navigationTitle("Phone upload")
        .navigationBarTitleDisplayMode(.inline)
        .keyboardDone()
        .task(id: link.phase) {
            if link.phase == .ready && !link.session.configLoading {
                link.loadConfig()
            }
        }
    }

    @ViewBuilder
    private func serverSection(_ kind: UploadKind, token: Binding<String>) -> some View {
        let loggerURL = configURL(kind)
        let storedURL = upload.servers[kind]
        let effectiveURL = (loggerURL?.isEmpty == false ? loggerURL : storedURL) ?? ""
        let usable = UploadOrigin.usable(effectiveURL)
        let mismatch = upload.needsReenter(kind: kind, loggerURL: loggerURL)
        let savedHost = upload.host(of: kind)
        let hasToken = upload.tokenSaved[kind] == true

        Section {
            if !effectiveURL.isEmpty {
                LabeledContent("Server") {
                    Text(effectiveURL)
                        .font(.footnote)
                        .foregroundStyle(.secondary)
                        .multilineTextAlignment(.trailing)
                        .textSelection(.enabled)
                }
            } else if link.session.configLoading {
                HStack(spacing: 8) {
                    ProgressView().controlSize(.small)
                    Text("Loading logger settings …").foregroundStyle(.secondary)
                }
            } else if link.phase != .ready {
                Text("Connect to the logger to read \(kind.configKey).").foregroundStyle(.secondary)
            } else {
                Text("Not set on the logger (\(kind.configKey)).").foregroundStyle(.secondary)
            }

            if !effectiveURL.isEmpty && !usable {
                Label {
                    Text("The iPhone reaches only servers with an https:// address. The logger goes on using WiFi for this one.")
                } icon: {
                    Image(systemName: "exclamationmark.triangle.fill").foregroundStyle(.orange)
                }
                .font(.footnote)
            }

            if mismatch {
                Label {
                    Text("The logger now uses a different server. Enter the token again for the new server.")
                } icon: {
                    Image(systemName: "exclamationmark.triangle.fill").foregroundStyle(.orange)
                }
                .font(.footnote)
            }

            if let savedHost {
                Label {
                    Text(hasToken ? "Token saved for \(savedHost)" : "Server saved for \(savedHost) (no token)")
                } icon: {
                    Image(systemName: hasToken ? "checkmark.circle.fill" : "info.circle")
                        .foregroundStyle(hasToken ? .green : .secondary)
                }
                .font(.footnote)
            }

            if let last = upload.lastSuccess[kind] {
                LabeledContent("Last success") { AgeText(last) }
            }

            if let err = upload.lastError[kind], !err.isEmpty {
                Label {
                    Text(err)
                } icon: {
                    Image(systemName: "exclamationmark.triangle.fill").foregroundStyle(.orange)
                }
                .font(.footnote)
            }

            if usable {
                SecureField(hasToken ? "New token" : "Token", text: token)
                    .autocorrectionDisabled()
                    .textInputAutocapitalization(.never)
                Button("Save") {
                    let value = token.wrappedValue
                    token.wrappedValue = ""
                    upload.save(kind: kind, server: effectiveURL, token: value)
                }
                .disabled(token.wrappedValue.isEmpty && (kind == .jolt || hasToken))   // an InfluxDB may need none
            }

            if storedURL != nil || hasToken {
                Button("Remove", role: .destructive) {
                    token.wrappedValue = ""
                    upload.remove(kind: kind)
                }
            }
        } header: {
            Text(kind.title)
        }
    }

    private func configURL(_ kind: UploadKind) -> String? {
        link.session.config
            .first { $0.meta.key == kind.configKey }?
            .value
            .trimmingCharacters(in: .whitespacesAndNewlines)
    }
}
