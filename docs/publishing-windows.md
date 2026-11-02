# Publishing to the Microsoft Store

Framebird ships to the Store as an **MSIX** package. The Store signs it, so no code-signing certificate is needed. After a one-time setup, releasing comes down to tagging `master` (the full release flow is in [branching.md](branching.md)):

```bash
git tag -a v0.2.0 -m "Framebird 0.2.0" && git push origin v0.2.0
```

The [Windows build workflow](../.github/workflows/windows.yml) then builds and tests that version, packages `Framebird-0.2.0-x64.msix` and submits it to the Store. Certification usually takes a few hours to 3 days, after which the update reaches users automatically.

Every other push still builds, tests and packages, and the MSIX is attached to the run as an artifact, but nothing is submitted.

## One-time setup

### 1. Create the developer account

Register at [storedeveloper.microsoft.com](https://storedeveloper.microsoft.com). Individual accounts are free; company accounts (for publishing as BirdsCode) cost a one-time fee and need business verification. Identity verification can take a few days.

### 2. Reserve the app

In [Partner Center](https://partner.microsoft.com/dashboard) → **Apps and games → New product → MSIX or PWA app**, reserve the name **Framebird**.

Open the app's **Product management → Product identity** page and note these four values:

| Partner Center field | GitHub variable |
| --- | --- |
| Store ID (12 characters, e.g. `9N...`) | `MSSTORE_PRODUCT_ID` |
| Package/Identity/Name | `MSSTORE_IDENTITY_NAME` |
| Package/Identity/Publisher (`CN=...`) | `MSSTORE_PUBLISHER` |
| Package/Properties/PublisherDisplayName | `MSSTORE_PUBLISHER_DISPLAY_NAME` |

These aren't secrets. Store them as repository variables:

```bash
gh variable set MSSTORE_IDENTITY_NAME --body "<Package/Identity/Name>"
gh variable set MSSTORE_PUBLISHER --body "CN=<...>"
gh variable set MSSTORE_PUBLISHER_DISPLAY_NAME --body "<PublisherDisplayName>"
```

Leave `MSSTORE_PRODUCT_ID` for step 5: setting it is what switches automatic publishing on.

### 3. Build a Store-ready package

Run the workflow once so the package carries your Store identity: **Actions → Windows build → Run workflow**. Download **Framebird-msix** from the finished run.

### 4. Make the first submission by hand

The Store needs a complete listing before automation can take over. In Partner Center, start a submission and fill in:

- **Pricing and availability:** Free.
- **Properties:** category *Photo & video*; website, privacy policy and support URLs (see below).
- **Age ratings:** complete the questionnaire.
- **Packages:** upload the `.msix` from step 3.
- **Store listings:** description, at least one screenshot (1366×768 or larger), and optionally a short "What's new" text.
- **Submission options:** Framebird declares the restricted capability `runFullTrust`, as every classic desktop app does. Explain it as: *"Framebird is a native Win32 desktop application."*

Submit, and wait for it to pass certification.

**Framebird website:** the pages live on the Framebird site, `framebird.sajadshafi.dev` (its own public repository, `sajadshafi/framebird-site`, served by GitHub Pages). Use these URLs in Partner Center:

| Field | URL |
| --- | --- |
| Website | `https://framebird.sajadshafi.dev/` |
| Privacy policy URL | `https://framebird.sajadshafi.dev/privacy/` |
| Support contact info | `https://framebird.sajadshafi.dev/support/` |
| Additional license terms | `https://framebird.sajadshafi.dev/terms/` |

Certification opens every one of these links, and a link that doesn't load fails the submission (policies 10.1.2.7 and 10.5.1). If the site's pages ever move, update these fields before resubmitting.

### 5. Connect GitHub to Partner Center

1. In Partner Center → **Account settings → User management → Microsoft Entra applications**, add an application. If you're asked to associate a Microsoft Entra tenant first, create a new one there; it's free. Give the application the **Manager** role.
2. On the application page, create a **key** (client secret).
3. Note the **Tenant ID**, **Client ID** and the **key**, plus your **Seller ID** from **Account settings → Legal info**.

Add them as secrets. Run these yourself so the values never appear in chat or logs:

```bash
gh secret set PARTNER_CENTER_TENANT_ID
gh secret set PARTNER_CENTER_SELLER_ID
gh secret set PARTNER_CENTER_CLIENT_ID
gh secret set PARTNER_CENTER_CLIENT_SECRET
gh variable set MSSTORE_PRODUCT_ID --body "<Store ID>"
```

Each `gh secret set` prompts for its value.

If your account type doesn't offer Microsoft Entra applications, everything up to step 4 still works: download the `.msix` from each tagged run and upload it as a new submission in Partner Center.

## Releasing an update

Follow the release steps in [branching.md](branching.md#shipping-a-release). In short: merge `release/X.Y.Z` into `master`, tag the merge `vX.Y.Z` and push the tag. Versions must always increase, and the workflow refuses to publish a tag that isn't on `master`. Then watch **Actions → Windows build** and follow certification in Partner Center.

## Testing a package locally

Store packages are unsigned until the Store signs them, so Windows won't install them as-is. To try one locally, install the build output directly instead: run `build\windows-release\desktop\windows\Framebird.exe`.
