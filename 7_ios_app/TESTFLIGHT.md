# Building the app on GitHub and installing it via TestFlight

GitHub builds on a Mac (`.github/workflows/ios.yml`). There are two stages:

- **On every push** that touches `7_ios_app/`, GitHub builds the app for the simulator and runs the protocol tests.
  No Apple account is needed for that. Compile errors show up before anything is signed.
- **At the push of a button** (Actions → "iOS app" → *Run workflow* → tick *Sign and upload to TestFlight*) GitHub
  signs the app and uploads it to App Store Connect. After 10 to 30 minutes of processing it shows up in TestFlight.

The app is archived unsigned and only signed during the upload, with a distribution certificate that Apple manages
for you through the API key. You do not have to create or export certificates, profiles or register devices.

## One-time setup

1. **Apple Developer Program.** TestFlight needs the paid membership (€99 a year). In App Store Connect under
   *Business* the current agreements must be accepted, otherwise the upload is rejected.

2. **Register the bundle ID.** [developer.apple.com](https://developer.apple.com/account/resources/identifiers/list)
   → *Identifiers* → **+** → *App IDs* → *App* → *Explicit*: `de.obd2logger.app`. The app needs no extra
   capabilities; Bluetooth is not one. If you use your own ID, for example `de.yourname.obd2logger`, enter it in
   GitHub as the variable `BUNDLE_ID` (step 6).

3. **Create the app in App Store Connect.** [appstoreconnect.apple.com](https://appstoreconnect.apple.com) → *Apps* →
   **+** → *New App*: platform iOS, a name, a primary language, the bundle ID from step 2, any SKU such as
   `obd2logger`. The name must be unique across the whole App Store, even if the app is never published.
   If "OBD2 Logger" is taken, use something like "OBD2 Logger RS". The name on the home screen stays "OBD2 Logger".

4. **Create an API key.** App Store Connect → *Users and Access* → *Integrations* → *App Store Connect
   API* → *Team Keys* → **+**. Choose **Admin** access: only then may Xcode create the distribution certificate
   itself. The `.p8` file can be downloaded **only once**. Note the *Key ID* and, at the top of the page, the
   *Issuer ID*.

5. **Team ID.** [developer.apple.com/account](https://developer.apple.com/account) → *Membership*: the
   ten-character team ID.

6. **Enter them in GitHub.** In the repository → *Settings* → *Secrets and variables* → *Actions*:

   | Secret | Contents |
   |---|---|
   | `APPLE_TEAM_ID` | team ID from step 5 |
   | `ASC_KEY_ID` | key ID from step 4 |
   | `ASC_ISSUER_ID` | issuer ID from step 4 |
   | `ASC_KEY_P8` | the whole content of the `.p8` file, including the lines `-----BEGIN PRIVATE KEY-----` and `-----END …` |

   Only with your own bundle ID, additionally under *Variables*: `BUNDLE_ID`.

   The `.p8` file never belongs in the repository; `.gitignore` excludes it.

7. **First upload.** Actions → "iOS app" → *Run workflow* → tick the box → *Run*. When it succeeds, the build shows up
   in App Store Connect under *TestFlight*. Create a group under *Internal Testing* there and add yourself. Install the
   **TestFlight** app on the iPhone and accept the invitation.

## Afterwards

- The build number is the workflow's run number and increases by itself. For a new visible version raise
  `MARKETING_VERSION` in `project.yml`.
- TestFlight builds run for 90 days. Then just upload again.
- If the test job fails, Xcode's error messages are in the log of the step "Build and test on a simulator".
- App Store Connect warns when the iOS SDK gets old (from April 2027 the iOS 27 SDK is required). GitHub updates
  Xcode on its runners; if not, replace `macos-26` in `ios.yml` with the newer runner label.

## When it gets stuck

| Message | Cause |
|---|---|
| `secret for … is missing` | step 6 incomplete |
| `No Accounts` / `No signing certificate` | key not created with the Admin role (step 4) |
| `No profiles for 'de.obd2logger.app'` | bundle ID not registered, or it differs from `BUNDLE_ID` (step 2) |
| Upload: `Invalid Bundle` / agreement | agreements in App Store Connect not accepted (step 1) |
| `Unable to find a destination` / unknown `runs-on` | GitHub changed the runner label: replace `macos-26` in `ios.yml` with the current one. App Store Connect requires a recent iOS SDK, i.e. a recent Xcode. |
