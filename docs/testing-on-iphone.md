# Testing on a real iPhone (no Mac needed)

GitHub Actions builds the iPhone app on every push that touches `ios/` and publishes an **unsigned** `Framebird.ipa`. Sideloadly signs it with your own Apple ID and installs it over USB from Windows.

## One-time setup

1. Install **Apple Devices** from the Microsoft Store (or iTunes). Sideloadly and Framebird's USB mode both need it.
2. Install **Sideloadly** from [sideloadly.io](https://sideloadly.io).
3. Connect the iPhone with a cable, unlock it and tap **Trust This Computer**.

## Get the build

From the repository on GitHub: **Actions → iOS build →** the latest green run **→ Artifacts → Framebird-ipa**. Unzip it to get `Framebird.ipa`.

Or with the GitHub CLI:

```bash
gh run download --name Framebird-ipa --dir build/ios
```

## Install with Sideloadly

1. Open Sideloadly and drag `Framebird.ipa` onto it.
2. Select your iPhone and enter your Apple ID. A free Apple ID works; a secondary one is fine too.
3. Click **Start**. Sideloadly signs the app (it may adjust the bundle ID so it's unique to your account) and installs it.
4. On the iPhone, turn on **Settings → Privacy & Security → Developer Mode** and restart when asked. This option only appears after the first sideloaded install.
5. Approve your developer profile: **Settings → General → VPN & Device Management →** your Apple ID **→ Trust**.

With a free Apple ID, the install expires after **7 days**. Re-run Sideloadly with the same `.ipa` to renew it.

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
