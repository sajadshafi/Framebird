# Prompt: Framebird landing page on GitHub Pages

Copy everything below the line into an AI coding agent (Claude Code, Cursor, etc.) that has access to a terminal, `git` and the GitHub CLI (`gh`). Attach or point it to these files from the Framebird repository:

- `assets/brand/framebird-logo.svg`: logo mark and wordmark
- `assets/brand/framebird-interface.svg`: interface concept illustration
- `assets/screenshots/windows-searching.png`, `windows-ready.png`, `windows-live.png`: real screenshots of the Windows app (crop a few pixels off the edges if neighbouring windows show)

Fill in the two placeholders first: `{{CUSTOM_DOMAIN}}` (for example `framebird.sajadshafi.dev`) and `{{GITHUB_OWNER}}` (for example `sajadshafi`).

---

You are building and deploying the public landing page for **Framebird**, a free app that turns an iPhone into a camera for a Windows PC. Work through the phases below in order, and stop to ask me only where it says **Ask**.

## 1. The product (source of truth: don't invent beyond this)

**Name:** Framebird. **Made by:** BirdsCode (Sajad Shafi). **Tagline:** "Your iPhone camera, ready on your computer."

**One-line pitch:** Turn the iPhone you already own into a quiet, dependable, high-quality camera for calls, streams and recordings on your computer.

**How it works:**
1. Install Framebird on the iPhone and on the Windows PC.
2. Connect with a USB cable, or keep both on the same Wi-Fi network. The PC finds the phone automatically; there are no pairing codes.
3. See the live preview and a clear **Ready** state, then press **Start camera**.

**Features that exist today:**
- Connects over **USB** (most stable, picks 1080p automatically) or **same-network Wi-Fi** (picks 720p automatically)
- Automatic discovery of the phone (Bonjour/mDNS on Wi-Fi, Apple's USB service over the cable)
- Live preview in one compact window with a clear status: Searching, Connecting, Ready, Live, Reconnecting
- Switch between the **rear and front cameras**
- Quality: **Auto**, or presets **720p 30 fps, 1080p 30 fps, 1080p 60 fps**
- Reconnects by itself after a dropped link, and resumes the camera without the user pressing Start again
- Steps quality down when the iPhone gets warm, and shows a notice
- Hardware H.264 encoding on the iPhone; native C++ app on Windows, light on CPU and memory

**Coming next (label clearly as "coming soon", never as available):**
- **Framebird Camera**: a virtual camera that Zoom, Teams, Google Meet, OBS and the Windows Camera app can select
- Mac desktop app
- Store releases: **Microsoft Store** and **App Store**

**Requirements:** iPhone with iOS 16 or later. Windows 10 (version 2004) or Windows 11, 64-bit. For USB: Apple's **Apple Devices** app from the Microsoft Store (or iTunes).

**Price:** free. No account, no subscription, no ads.

**Privacy (a core selling point):** Video travels directly from the iPhone to the computer, over the cable or the local network, never through a server. BirdsCode runs no servers for Framebird. No accounts, no analytics, no tracking, no microphone use.

**Status:** in development. Not yet in the stores.

**Existing pages to link to (don't rewrite them):**
- Privacy policy: https://framebird.sajadshafi.dev/privacy/
- Terms of use: https://framebird.sajadshafi.dev/terms/
- Support: https://framebird.sajadshafi.dev/support/
- Contact: info@sajadshafi.com

### Honesty rules (strict)

- Don't invent testimonials, ratings, user counts, press logos, awards or download numbers.
- Don't claim compatibility with Zoom, Teams, Meet, OBS or any other app yet. Those depend on the coming virtual camera.
- Don't promise exact latency, battery life or frame-rate figures beyond the presets listed above.
- Don't show App Store or Microsoft Store badges as links, because the apps aren't published. Show a "Coming soon to the Microsoft Store and the App Store" note instead. Leave clearly marked TODO comments where the real store links will go.
- No email signup forms: there's no backend.

## 2. Design

**Personality:** calm, trustworthy, precise; "stays out of the way". Think Apple-product-page clarity with a developer-tool edge. Not loud, not gimmicky.

**Theme:** dark-first, with a light theme that follows `prefers-color-scheme`. Dark palette, taken from the app:

| Token | Hex |
| --- | --- |
| background | `#0B1117` / surface `#141D26` / raised `#18232C` |
| border | `#34434C` |
| text | primary `#EEF4F3`, secondary `#A9C3BC`, muted `#7D8F93` |
| accent | `#46C5AE` (hover `#5AD4BE`); text on accent `#102B29` |
| brand gradient | `#83F0D0` → `#39BDEB` (logo ring) |
| status | ready `#54D6AD`, warning `#E6BD68`, error `#F27770` |

Derive a matching light palette with the same accent. Keep contrast at WCAG AA or better in both themes.

**Type:** one clean sans-serif (system UI stack, or Inter / Manrope self-hosted). Generous spacing, a large confident hero headline, short paragraphs.

**Visuals:** use the provided logo SVG (the wordmark text is dark; recolour it for the dark theme or use only the mark), the interface concept SVG, and the real screenshots, shown inside a subtle window frame with a soft accent glow. A small, tasteful CSS animation is welcome (e.g. the status dot pulsing from "Ready" to "Live"); respect `prefers-reduced-motion`.

## 3. Page structure (single page)

1. **Header:** logo, anchor links (How it works, Features, Privacy, FAQ), theme follows the system.
2. **Hero:** tagline, pitch, primary CTA "Coming soon to Microsoft Store & App Store" (non-link badge) and secondary CTA "How it works" (anchor). Hero image: `windows-live.png` in a window frame.
3. **How it works:** the 3 steps, with USB vs Wi-Fi explained in one line each.
4. **Features:** a grid built from the features list, with simple inline SVG icons.
5. **Screens:** Searching → Ready → Live, the three screenshots with one-line captions.
6. **Private by design:** the privacy points, with a link to the privacy policy.
7. **Requirements:** a compact table.
8. **Roadmap:** "Available now (preview)" vs "Coming soon" (virtual camera, Mac app, store releases).
9. **FAQ:** Is it free? (yes) · Does video go to the cloud? (no) · Can I use it in Zoom/Teams? (coming with Framebird Camera) · USB or Wi-Fi? · Does it work with Android or Mac? (Mac planned; Android not planned) · Where do I get help? (support link)
10. **Footer:** © {current year} BirdsCode · Privacy · Terms · Support · Contact email.

## 4. Technical requirements

- **Static site, no framework, no build step:** `index.html`, `styles.css`, and at most a few lines of vanilla JS. No external runtime dependencies, trackers or analytics, and no cookies.
- Semantic HTML, a single `h1`, landmarks, alt text, visible focus styles, keyboard navigable.
- Responsive from 360 px to wide desktop. Images get explicit `width`/`height`, `loading="lazy"` below the fold, and optimised file sizes (convert screenshots to WebP, keeping a PNG fallback via `<picture>`).
- **SEO and sharing:** `<title>` "Framebird: your iPhone camera, ready on your computer", meta description, canonical `https://{{CUSTOM_DOMAIN}}/`, Open Graph and Twitter tags, plus a **1200×630 `og-image.png`** you create (logo + tagline + screenshot on the dark background; build it as SVG and render it to PNG). Add a JSON-LD `SoftwareApplication` block (name, operatingSystem "Windows, iOS", applicationCategory "MultimediaApplication", offers price 0) with no ratings.
- Favicon set from the logo mark (SVG favicon plus 32 px PNG and 180 px Apple touch icon), and `site.webmanifest`.
- `robots.txt`, `sitemap.xml`, and a `404.html` in the same style.
- Target Lighthouse **95+** for Performance, Accessibility, Best Practices and SEO, on mobile and desktop.

## 5. Build, review, then deploy

**Phase A: build locally.** Create the site in a new folder `framebird-site/`. Serve it locally (`npx serve` or `python -m http.server`), check it at mobile and desktop widths in both themes, and fix anything that overflows or has low contrast. Show me screenshots of both widths.

**Ask:** wait for my approval of the design and copy before publishing anything.

**Phase B: repository.** GitHub Pages on a private repository needs a paid plan, so this site goes in its **own public repository**, separate from the private app code:

```bash
gh repo create {{GITHUB_OWNER}}/framebird-site --public --description "Framebird landing page"
```

Add a `README.md` describing the site, and a `CNAME` file at the site root containing exactly `{{CUSTOM_DOMAIN}}`.

**Phase C: deploy with GitHub Actions.** Add `.github/workflows/pages.yml` using the official actions (`actions/configure-pages`, `actions/upload-pages-artifact`, `actions/deploy-pages`), triggered on pushes to `main` and manual dispatch, with `pages: write` and `id-token: write` permissions. Enable Pages with the Actions source:

```bash
gh api -X POST repos/{{GITHUB_OWNER}}/framebird-site/pages -f build_type=workflow
```

Push, wait for the workflow to finish, and confirm the site loads at `https://{{GITHUB_OWNER}}.github.io/framebird-site/`. Make all asset paths relative, so the site works both there and on the custom domain.

**Phase D: custom domain.**
1. Set the domain: `gh api -X PUT repos/{{GITHUB_OWNER}}/framebird-site/pages -f cname={{CUSTOM_DOMAIN}}`.
2. Tell me the exact DNS record to add at my DNS provider:
   - for a subdomain such as `framebird.sajadshafi.dev`: **CNAME** `framebird` → `{{GITHUB_OWNER}}.github.io`
   - for an apex domain: **A** records `185.199.108.153`, `185.199.109.153`, `185.199.110.153`, `185.199.111.153` (plus the matching AAAA records)
3. **Ask:** wait for me to confirm the DNS record is added.
4. Check DNS (`nslookup {{CUSTOM_DOMAIN}}`), then wait for GitHub to issue the certificate and turn on **Enforce HTTPS**: `gh api -X PUT repos/{{GITHUB_OWNER}}/framebird-site/pages -F https_enforced=true`. `.dev` domains only work over HTTPS, so the site won't load until the certificate exists, which can take up to an hour after DNS resolves.
5. Recommend that I verify the domain for my GitHub account (Settings → Pages → Verified domains), so no one else can claim it.

**Phase E: report.** Give me the live URL, the Lighthouse scores, the list of files, and a short "how to edit the site" note: edit, commit and push to `main`, and it redeploys automatically.
