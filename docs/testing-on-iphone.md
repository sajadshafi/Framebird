# Testing on a real iPhone (no Mac needed)

GitHub Actions builds the iPhone app on every push that touches `ios/` and publishes an **unsigned** `Framebird.ipa`. Sideloadly signs it with your own Apple ID and installs it over USB from Windows.

## One-time setup

1. Install **Apple Devices** from the Microsoft Store (or iTunes). Sideloadly and Framebird's USB mode both need it.
2. Install **Sideloadly** from [sideloadly.io](https://sideloadly.io).
3. Connect the iPhone with a cable, unlock it and tap **Trust This Computer**.

## Get the build

From the repository on GitHub: **Actions → iOS build →** the latest green run **for the branch you're testing → Artifacts → Framebird-ipa**. Unzip it to get `Framebird.ipa`. Runs from different branches sit in the same list, and an older branch's build lacks newer features, so check the branch name on the run. Its summary shows the build number and commit, e.g. `build 12, commit 1a2b3c4, branch feature/camera-controls`.

Or with the GitHub CLI, for a branch:

```bash
gh run list --workflow ios.yml --branch feature/camera-controls --limit 1
gh run download <run-id> --name Framebird-ipa --dir build/ios
```

## Install with Sideloadly

1. Open Sideloadly and drag `Framebird.ipa` onto it.
2. Select your iPhone and enter your Apple ID. A free Apple ID works; a secondary one is fine too.
3. Click **Start**. Sideloadly signs the app (it may adjust the bundle ID so it's unique to your account) and installs it.
4. On the iPhone, turn on **Settings → Privacy & Security → Developer Mode** and restart when asked. This option only appears after the first sideloaded install.
5. Approve your developer profile: **Settings → General → VPN & Device Management →** your Apple ID **→ Trust**.

With a free Apple ID, the install expires after **7 days**. Re-run Sideloadly with the same `.ipa` to renew it.

## Check which build is installed

Tap **ⓘ** at the top of the Framebird app on the iPhone. About lists the version, the CI build number, the commit and the branch; the build number also shows at the bottom of the main screen. Once connected, the desktop shows the same under **⋯** and **⋯ → About Framebird**. If the desktop says the iPhone app is an older build, the phone is still running a build from before camera settings: install a newer `.ipa`, open the app again, and reconnect. If Sideloadly changed the bundle ID, an older copy may still be on the phone; delete it so you open the right one.

## First run

1. Open Framebird on the iPhone. Allow **Camera** and **Local Network** access. Local Network access is required for Wi-Fi discovery.
2. On Windows, close the phone simulator if it's running, then start `Framebird.exe`.
3. **USB:** keep the cable in; the app picks 1080p automatically. **Wi-Fi:** unplug, with both devices on the same network; the app picks 720p automatically.
4. Press **Start camera**.

## What to watch during a test

- Time from opening both apps to seeing the first picture
- Smoothness: the frame rate shown in the bottom-right of the preview should hold steady
- Unplug and replug the cable, or toggle Wi-Fi: it should reconnect and resume on its own
- Switch between the front and rear cameras, and change quality presets
- Phone temperature and battery drain over a 30-minute session
