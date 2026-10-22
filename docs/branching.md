# Branching and releases

Framebird uses **Git Flow (lite)**: a stable `master` that always matches what is live in the stores, a `develop` branch where work comes together, and short-lived branches for features, releases and hotfixes.

The guiding rule: **work enters once, at the bottom, and whole branches are promoted upwards.** A feature is merged into `develop` only. It reaches `master` inside a release branch, never on its own.

```
feature/usb-reconnect ─┐
feature/virtual-cam ───┤ PR (squash)
                       ▼
develop  ──●───●───●───●───────────●────●──▶   integration, always buildable
                    \             ↗    ↗
release/0.2.0        ●──fix──fix─●     │       freeze, test, store review
                                  \    │
master   ──────────────────────────●───●──▶    = what's live in the stores
                                 v0.2.0 ↖
hotfix/0.2.1 ─────────────────────────●        urgent fix for a live version
```

## Branches

| Branch | Created from | Merges into | Lifetime | Purpose |
| --- | --- | --- | --- | --- |
| `master` | — | — | permanent | Exactly what's released. Every merge is tagged `vX.Y.Z` |
| `develop` | `master` | — | permanent | Integration. Default branch; must always build and pass tests |
| `feature/<name>` | `develop` | `develop` | days | One piece of work |
| `release/X.Y.Z` | `develop` | `master`, then `develop` | until shipped | Feature freeze: fixes, version bump, store listing only |
| `hotfix/X.Y.Z` | `master` | `master`, then `develop` | hours | Urgent fix for the live version |

### Naming

- Features: `feature/<short-kebab-description>`, e.g. `feature/virtual-camera`, `feature/wifi-pairing`. Bug fixes that aren't urgent are features too: `feature/fix-reconnect-loop`.
- Releases and hotfixes carry the version they will ship as: `release/0.2.0`, `hotfix/0.2.1`.
- Tags: `vX.Y.Z`, only ever on `master`.

### Versions

Semantic versioning, `MAJOR.MINOR.PATCH`:

- **MINOR** (0.2.0 → 0.3.0) for a release with new features: cut from `develop`.
- **PATCH** (0.2.0 → 0.2.1) for a hotfix: cut from `master`.
- **MAJOR** once Framebird makes compatibility promises, e.g. a protocol version change that breaks older phones.

The version lives in one place: `FRAMEBIRD_VERSION` in the root [CMakeLists.txt](../CMakeLists.txt). The release tag must match it. The iPhone app's `MARKETING_VERSION` in [ios/project.yml](../ios/project.yml) is bumped alongside it.

## Day-to-day: a feature

```bash
git switch develop && git pull
git switch -c feature/wifi-pairing

# ...commit as you go...
git push -u origin feature/wifi-pairing
gh pr create --base develop --fill
```

When CI is green, **squash-merge** the PR. One feature becomes one commit on `develop`, with the PR description as its message:

```bash
gh pr merge --squash --delete-branch
```

If `develop` has moved on and the PR conflicts, bring `develop` into the feature branch (`git merge develop`), resolve, and push again.

## Shipping: a release

1. **Cut the release branch** once the features for the version are on `develop`:
   ```bash
   git switch develop && git pull
   git switch -c release/0.2.0
   ```
2. **Bump the version** to `0.2.0` in `CMakeLists.txt` (`FRAMEBIRD_VERSION`) and `ios/project.yml` (`MARKETING_VERSION`), commit, and push. From here on, only fixes, version and listing changes go on this branch; new features keep landing on `develop`.
3. **Test on real devices** with the CI builds of the release branch: the **Framebird-ipa** artifact via Sideloadly ([guide](testing-on-iphone.md)) and the **Framebird-msix** artifact on Windows. Fix bugs directly on `release/0.2.0`.
4. **Ship it** by merging into `master` and tagging. Use a merge commit here, not a squash, so `master` keeps the release's history:
   ```bash
   gh pr create --base master --head release/0.2.0 --title "Release 0.2.0" --fill
   gh pr merge --merge
   git switch master && git pull
   git tag -a v0.2.0 -m "Framebird 0.2.0"
   git push origin v0.2.0
   ```
   The tag triggers the Windows workflow, which submits the MSIX to the Microsoft Store ([setup](publishing-windows.md)).
5. **Merge the release back into `develop`** so its fixes aren't lost, then delete the branch:
   ```bash
   git switch develop && git pull
   git merge --no-ff release/0.2.0 -m "Merge release/0.2.0 into develop"
   git push
   git push origin --delete release/0.2.0
   ```

## Emergencies: a hotfix

For a bug in the live version that can't wait for the next release:

```bash
git switch master && git pull
git switch -c hotfix/0.2.1
# fix, bump FRAMEBIRD_VERSION and MARKETING_VERSION to 0.2.1, test the CI builds
```

Then ship it exactly like a release: steps 4 and 5 above, with `hotfix/0.2.1` and `v0.2.1`. If a release branch is open at the same time, merge the hotfix into it as well.

## What CI does on each branch

| Event | Windows workflow | iOS workflow |
| --- | --- | --- |
| Push to any branch, or a PR | Build, test, package `Framebird-msix` | Build `Framebird-ipa` (when `ios/` changed) |
| Tag `vX.Y.Z` on `master` | Also **submits to the Microsoft Store** | — (App Store upload comes later) |
| Tag not on `master` | Builds, but publishing is refused | — |

Publishing is guarded twice: the Store must be configured (`MSSTORE_PRODUCT_ID` is set), and the tagged commit must be on `master`.

## Rules worth keeping

- Never commit directly to `master` or `develop`; everything arrives through a PR or a release/hotfix merge.
- Never merge a feature branch into `master`, or a release branch into another release branch.
- Tag only on `master`, and only once per version: store versions can never go backwards or repeat.
- Keep feature branches short. Merge `develop` into long-running ones regularly.

GitHub can enforce the first rule with branch protection, but on private repositories that needs a paid plan (GitHub Pro). Until then these rules are followed by convention.
