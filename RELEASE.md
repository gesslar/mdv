# Releasing

How a release of mdv is cut, what it publishes, and the non-obvious parts of
the pipeline. If you find yourself wondering "why is *that* there", the answer
is probably in **[Lessons & quirks](#lessons--quirks)**. Read those before
"cleaning things up".

## Cutting a release

The release workflow is **started by hand and gated on the version**: it only
does anything when `VERSION` in `CMakeLists.txt` is ahead of the latest
`v*.*.*` tag.

1. Check the **Quality** workflow is green on `main`. It runs `make test` on
   Fedora 44, Fedora 45, Ubuntu 26.04, Windows and macOS; the release workflow
   itself does not run the tests. If the release changes packaging, check the
   **Packages** workflow too: it builds the AppImage and the Flatpak, starts
   both (`scripts/appimage-smoke.sh`, `scripts/flatpak-smoke.sh`), and runs
   Flathub's linter, on every pull request that touches packaging.
2. Bump `VERSION` in `CMakeLists.txt` and merge that to `main`.
3. Start the workflow: Actions tab → **Release** → **Run workflow** → leave
   the **"Build + diagnose only"** box **unticked** → **Run workflow**.
4. When it finishes, check the new entry on the Releases page.
5. Check the Store submission in Partner Center: the workflow submits it, and
   certification follows (see [Microsoft Store](#microsoft-store-msix) below).

If the version has not moved, the workflow ends green with a "nothing to
release" notice and builds nothing.

## What a release publishes

| File | Where it ends up | Built on |
| --- | --- | --- |
| `mdv-<v>-win64.exe` (NSIS installer) | GitHub Release, then winget by pull request | Windows runner, official Qt + MinGW |
| `mdv-<v>-macos-arm64.dmg` | GitHub Release | macOS runner (Apple Silicon), official Qt; signed with Developer ID, notarized and stapled |
| `mdv-<v>-x86_64.deb` | GitHub Release, then deb.gesslar.dev automatically | Ubuntu container |
| `mdv-<v>-fc44-x86_64.rpm`, `mdv-<v>-fc45-x86_64.rpm` | GitHub Release, then rpm.gesslar.dev automatically | one Fedora container per release |
| `mdv-<v>-x86_64.AppImage` | GitHub Release | Fedora container |
| `mdv-<v>-x86_64.AppImage.zsync` | GitHub Release | written with the AppImage; lets AppImage updaters fetch only what changed |
| `mdv-<v>-x86_64.flatpak` | GitHub Release, then fp.gesslar.dev automatically | flatpak-builder, KDE runtime |
| `mdv-<v>-x64.msix` (Store package) | the workflow run's artifacts only | Windows runner |

The workflow also creates and pushes the `v<version>` tag, and writes the
release notes from the pull requests merged since the previous tag.

After the Release is published, the **Publish** workflow adds its packages
to the self-hosted repositories on gesslar.dev: the rpms to the dnf
repository at rpm.gesslar.dev, the deb to the APT repository at
deb.gesslar.dev, and the Flatpak bundle to the Flatpak repository at
fp.gesslar.dev. The work is done by
[`PublishRpm`](https://github.com/gesslar/Maint/blob/main/docs/Publish-Rpm.md),
[`PublishDeb`](https://github.com/gesslar/Maint/blob/main/docs/Publish-Deb.md)
and
[`PublishFlatpak`](https://github.com/gesslar/Maint/blob/main/docs/Publish-Flatpak.md)
in gesslar/Maint: each pulls its repository from the server under a lock,
adds and signs the new packages, rebuilds and signs the index, and pushes it
back. To publish
or re-publish an existing release by hand: Actions → **Publish** → **Run
workflow**, with the tag (tick "Do everything except the upload" to see what
it would change first). It uses the `GPG_PRIVATE_KEY`, `GPG_PASSPHRASE`,
`SSH_PRIVATE_KEY`, `SSH_KNOWN_HOSTS`, `SFTP_SERVER`, `SFTP_USERNAME`,
`RPM_REPO`, `DEB_REPO` and `FP_REPO` secrets.

The `site` job then starts the Release workflow in
[gesslar/m-d-v.app](https://github.com/gesslar/m-d-v.app), so
https://m-d-v.app shows the new version and download links. It uses the
`SITE_DEPLOY_TOKEN` secret: a fine-grained personal access token limited to
that repository, with **Actions: read and write**. Without the secret the job
only warns; with an expired token it fails, which affects nothing else. The
site also rebuilds itself daily.

The tag is created only **after** every build passes, so a failed build never
leaves a tag pointing at code that did not ship. It is pinned to the commit the
run built (`github.sha`), so a push to `main` during the run can't move it.

## Dry run

Tick **"Build + diagnose only"** to run every build and skip the tag and
release jobs. The built files are attached to the run as artifacts; nothing
touches git or the Releases page. Use it after changing the workflow or the
packaging.

A dry run is still gated on the version: if `VERSION` matches the latest tag,
it builds nothing. To exercise the builds without releasing:

1. On a branch, push a temporary commit that bumps `VERSION`.
2. Run the workflow **on that branch** with the box ticked.
3. Remove the temporary commit before the branch is merged.

A dry run does not exercise the `tag` and `release` jobs.

## AppImage updates

The AppImage carries update information pointing at this repository's
latest GitHub Release
(`gh-releases-zsync|gesslar|mdv|latest|mdv-*-x86_64.AppImage.zsync`, set in
`scripts/appimage.sh`). AppImage updaters such as Gear Lever, AppImageUpdate
and AppImageLauncher read it, find the newest Release, and use the `.zsync`
file attached beside the AppImage to download only the blocks that changed.
So both files must be on every Release; the workflow attaches them. Builds
made with `UPDATE_INFO=""` carry no update information.

The release workflow also signs the AppImage with the same key as the
Flatpak and the self-hosted repositories (`MDV_SIGN_KEY`, with the
`GPG_PRIVATE_KEY` and `GPG_PASSPHRASE` secrets), so an updater can check
that an update came from the same publisher. Local builds are unsigned.

## Flatpak repository

Flatpak updates come from a signed repository, not from GitHub Releases, so
mdv's is hosted at **https://fp.gesslar.dev** and published there by the
Publish workflow after each release (see above). Users install with
`flatpak install https://fp.gesslar.dev/dev.gesslar.mdv.flatpakref` (or add the
whole remote from `https://fp.gesslar.dev/gesslar.flatpakrepo`) and then get
updates through `flatpak update` and software centres.

The `.flatpak` on the GitHub Release is signed with the repository's key and
carries its address and public key, so installing the file directly also
subscribes to updates. The release workflow's flatpak job does the signing
with the `GPG_PRIVATE_KEY` and `GPG_PASSPHRASE` repository secrets
(`docker/dist.sh` imports the key into a throwaway keyring; the flags are in
`Makefile.dist.linux`). Local builds have no key and come out unsigned, without
the repository address, because Flatpak refuses a bundle that names a key but
isn't signed with it.

The public key is `resources/flatpak/fp.gesslar.dev.gpg`. If the repository's
signing key ever changes, replace that file, the two secrets, and the
fingerprint in `.github/workflows/Release.yml` together, along with
`keys/gesslar.dev.asc` in gesslar/Maint (the publish workflows refuse any
other key); bundles signed with the old key stop receiving updates.

## macOS signing and notarization

The `.dmg` is signed with an Apple Developer ID and notarized, so it opens
without a Gatekeeper warning. The `macos` job reads five repository secrets:

| Secret | What it is |
| --- | --- |
| `MACOS_SIGNING_KEY` | The certificate's RSA private key (PEM). Reused each year. |
| `MACOS_SIGNING_CERT_BASE64` | The Developer ID Application certificate (G2), base64 of the `.cer`. Kept as a secret because its subject is the owner's legal name. |
| `MACOS_NOTARY_KEY` | An App Store Connect API key (`.p8`, Developer role) for the notary service. |
| `MACOS_NOTARY_KEY_ID`, `MACOS_NOTARY_ISSUER_ID` | That key's ID and issuer. |

The job builds a `.p12` from the key and certificate, imports it into a
temporary keychain with Apple's G2 intermediate (checked against its known
fingerprint), and passes the certificate's SHA-1 hash to
`scripts/macos-dmg.sh` as `MDV_SIGN_IDENTITY`, so the owner's name isn't
printed. The keychain and key files are deleted when the job ends. Without the
secrets the `.dmg` is signed ad hoc and the job warns.

The certificate lasts a year. The **Certificate reminder** workflow
(`.github/workflows/CertificateReminder.yml`) checks it every Monday and opens
one issue, labelled `certificate-renewal`, once it is 30 days or fewer from
expiring. Renewing means creating the new certificate on Apple's site by hand
and running `work/mac/renew.sh` on liam (kept locally, not in the repo). If
it lapses, releases fail at the macOS job; apps already released keep working,
because they were signed with a secure timestamp.

## Microsoft Store (MSIX)

The installer on the GitHub Release is **unsigned**, and is meant to stay that
way: it is for people who don't want the Store. The signed Windows build is
the **Store** one. The Store signs the package on submission, so Store users
see no SmartScreen warning.

The `windows` job builds the Store package (`make msix`) and attaches it to
the workflow run as an artifact named **`store-msix`**. It is deliberately not
added to the GitHub Release: an unsigned `.msix` can't be installed, so it
would only be a broken download there.

After a release, the `store` job submits that package to the Store by itself
(`.github/workflows/Store.yml`, using Microsoft's Store CLI). Certification
follows; Partner Center shows its progress. The new submission starts as a
copy of the last published one, so the listing, price and screenshots carry
over. Its "What's new in this version" text is set to a link to the
release notes on GitHub; if that step fails, the job warns and submits the
package with the previous version's text.

If the job stops because Partner Center already has a submission:

- **In certification:** wait for it to finish, then run the job again.
- **An unfinished draft:** submit or delete it there, then run the job again.
  Submitting from here would delete the draft, listing edits included.

The **Store** workflow also runs on its own (Actions → Store → Run workflow):

| `mode` | Does |
|---|---|
| `check` | Signs in and prints the current submission's status. Changes nothing. |
| `submit` | Uploads the MSIX from the Release run given in `run_id`, and submits it for certification. |

It uses these repository secrets:

| Secret | What it is |
|---|---|
| `MS_TENANT_ID` | The Entra tenant linked to Partner Center. |
| `MS_CLIENT_ID`, `MS_CLIENT_SECRET` | An Entra app with the Manager role in Partner Center. The client secret expires on 12 December 2028; renew it in Entra (App registrations → the app → Certificates & secrets) and update it here. |
| `MS_SELLER_ID` | The Partner Center seller ID. |
| `MS_STORE_ID` | mdv's Store product ID. |

The package is packed directly from the built
files (not captured from the installer), with a manifest kept in
`scripts/msix/`. See `DEVELOPMENT.md` for how it is built and how to try one
locally.

Do **not** add `signtool` or certificate steps to either Windows build.

## winget

`winget install gesslar.mdv` installs the NSIS installer from the GitHub
Release. winget's community repository
([microsoft/winget-pkgs](https://github.com/microsoft/winget-pkgs)) does not
follow the Release or the Store: each version is a set of manifest files added
there by pull request.

After a release, the `winget` job opens that pull request
(`.github/workflows/Winget.yml`, which calls
[`PublishWinget`](https://github.com/gesslar/Maint/blob/main/docs/Publish-Winget.md)
in gesslar/Maint). It runs [komac](https://github.com/russellbanks/Komac),
which reads the installer, copies the rest of the manifest from the newest
version winget has, sets the release page as the release notes link, and
opens the pull request from the fork `gesslar/winget-pkgs`. Microsoft's
checks and a moderator merge it later; the job does not wait for that, and the
run's summary links to the pull request.

To change what winget shows for mdv (description, tags, installer switches),
edit the manifest in a pull request to winget-pkgs. The next release copies
from it.

The **Winget** workflow also runs on its own (Actions → Winget → Run
workflow) with a tag, to submit an existing release; tick the dry run box to
print the manifest without opening a pull request. A version winget already
has is skipped. While a pull request for the version is still open, the job
fails with a link to it.

It uses the `WINGET_TOKEN` secret: a classic personal access token with the
`public_repo` scope. A fine-grained token can't open the pull request.

## How the workflow is put together

`.github/workflows/release.yml` has six jobs:

| Job | What it does |
| --- | --- |
| `determine-version` | Reads `VERSION` from `CMakeLists.txt` and compares it with the existing `v*.*.*` tags (`gesslar/new-version-questionmark`). Outputs the version on a bump, or a 🙅🏻‍♂️ sentinel when nothing changed; every later job checks for the sentinel. |
| `windows` | Installs Qt + MinGW (`jurplel/install-qt-action`) and NSIS + GNU make (Chocolatey). Runs `make windows`, checks the staged files are self-contained (`scripts/check-windows-stage.sh`), then runs `make msix` and the Windows App Certification Kit on the result (`scripts/msix/appcert.ps1`; a failed required test fails the job). Uploads the installer and the Store package as separate artifacts. |
| `macos` | Installs Qt (`jurplel/install-qt-action`) and Ninja (Homebrew). Loads the Developer ID certificate into a temporary keychain and writes the notary key to a file (deleted at the end of the job). Runs `make macos`, which signs, notarizes and staples the `.dmg`, then `scripts/check-macos-app.sh` on the `.dmg` with the runner's Qt moved aside, so the app has to start from what it bundles. Uploads the `.dmg`. |
| `linux` (matrix: deb / rpm / appimage / flatpak) | Each entry runs `docker/dist.sh <format>` in a pinned container and uploads what it built. The `rpm` entry builds one package per Fedora release, one after the other. The `appimage` entry then starts the AppImage under Xvfb in Ubuntu 22.04 and base-Fedora containers (`scripts/appimage-smoke.sh`), covering its bundled-glibc and host-glibc modes, and fails if it exits early. |
| `tag` | Creates and pushes `v<version>`. Runs only if every build passed and it is not a dry run. |
| `release` | Downloads the artifacts and creates the GitHub Release with generated notes, attaching everything except the Store `.msix`. |
| `store` | Calls `Store.yml`, which submits the run's MSIX to the Microsoft Store. |
| `winget` | Calls `Winget.yml`, which opens the pull request that adds the release to winget. |

The four `linux` entries, the `windows` job and the `macos` job run in parallel, so a run takes
as long as its slowest job: about 6 minutes with a warm cache. The matrix uses
`fail-fast: false`, so one failing format does not cancel the others and a
single run reports every result.

### Why it is started by hand, not by pushing a tag

The workflow creates the tag itself, so triggering on a tag push would either
loop or run against a ref that no longer matches the commit that was built.
Starting it by hand and checking the version inside the run splits the decision
cleanly: you decide *when*, the `VERSION` bump decides *whether*.

## Things that need updating over time

| When | Change |
| --- | --- |
| A new Fedora release ships, or an old one reaches end of life | `RPM_RELEASES` in `docker/dist.sh` (the releases that get an `.rpm`), and the file names in the table above. `BASE_RELEASE` in the same file is the Fedora that builds the AppImage. |
| A new Ubuntu LTS should build the `.deb` | `DEB_RELEASE` in `docker/dist.sh`. The `.deb` runs on any Debian-family system whose Qt is at least as new as that release's. |
| md4c tags a release containing the tab fix | Replace the pinned commit with the tag, in both `CMakeLists.txt` and `dev.gesslar.mdv.yml`. |
| KSyntaxHighlighting is updated | Its pin in `CMakeLists.txt`. |
| The macOS signing certificate nears expiry (yearly) | The **Certificate reminder** workflow opens an issue 30 days ahead. Run `work/mac/renew.sh` on liam: it opens Apple's page, checks the new certificate and updates `MACOS_SIGNING_CERT_BASE64`. The private key and notary key don't change. |
| The Qt version changes | `version` in the `windows` and `macos` jobs (and the matching jobs in `Quality.yml`), and `runtime-version` in `dev.gesslar.mdv.yml`. The Windows build stays on the Qt version the KDE Flatpak runtime offers, so all packages are built against comparable Qt. |

## Lessons & quirks

These exist because we hit the problem and have no good fix from inside the
repo. None of them is leftover cruft; don't remove one without reading the
"why".

### Windows: everything the app links must be in the package

On a user's machine there is no Qt or MinGW on `PATH`, and a Store package
never searches `PATH` at all. A library that is linked as a DLL but not staged
builds and packages cleanly, then fails on launch with "X.dll was not found".
Nothing in the build or the tests notices, because in the build folder the DLL
sits next to the app.

Two things guard against it:

- `CMakeLists.txt` forces `BUILD_SHARED_LIBS` off in the cache before
  KSyntaxHighlighting is added, so that library is linked into `mdv.exe`.
  KDE's build settings would otherwise turn it on.
- The `windows` job runs `scripts/check-windows-stage.sh`, which reads the
  import tables of the staged files and fails if a DLL is neither staged nor
  part of Windows.

### Flatpak's `appstream-compose: false` is deliberate

`dev.gesslar.mdv.yml` sets `appstream-compose: false`. It looks like a
forgotten TODO, but it works around an upstream bug in **glycin** (the image
loader `appstreamcli compose` uses to thumbnail the app icon):

1. Glycin sandboxes its loader with `bwrap --unshare-all`, which creates a new
   network namespace and brings up loopback inside it.
2. On GitHub-hosted runners the kernel refuses that
   (`bwrap: loopback: Failed RTM_NEWADDR: Operation not permitted`), even
   inside a `--privileged` container.
3. Glycin probes for a working bwrap first and *would* fall back to running
   unsandboxed, which works on the runner. But the probe matches one specific
   error string and ignores exit codes, so it misses this error and concludes
   bwrap works.
4. The loader exits with status 1, appstreamcli reports `E: file-read-error`
   against the icon, and the bundle build fails.

WSL2's kernel does not restrict that operation the same way, which is why
`make linux` succeeded there against the same image.

**Cost of skipping compose:** compose also writes the AppStream catalog
(`/share/app-info/xmls/dev.gesslar.mdv.xml.gz`), which is where Flatpak reads an
installed app's version, summary and licence. Without it, `flatpak info` and
app managers such as Warehouse show "No version information found". The
manifest therefore runs `scripts/flatpak-catalog.sh` after installing mdv,
which writes the catalog from the installed metainfo and names the icon by its
theme name, so no image has to be rendered.

**Flathub runs its own compose on submission**, so before a Flathub submission
set `appstream-compose` back to `true` (or delete the line), drop the
`post-install` step, and pin the screenshot URLs in the metainfo to a release
tag instead of `main`.

### Building the Linux packages on a Windows machine needs WSL2

`make linux` works directly on a Linux host. On Windows it needs **WSL2**, not
Git Bash:

- Git Bash rewrites the paths in `docker run -v` flags
  (`-v /etc/passwd:/etc/passwd:ro` becomes a `C:\Program Files\Git\...` path),
  and `docker/dist.sh` fails at startup with "Access is denied".
- Inside WSL2, build from the **Linux home directory**, not from `/mnt/c/...`.
  flatpak-builder's `eu-strip` step fails on the Windows mount with "No such
  file or directory" while creating split-debug files.

```bash
# In a WSL2 shell
cd ~
git clone https://github.com/gesslar/mdv.git
cd mdv
make linux
```

### Actions are pinned to major versions

The external actions in the workflow are pinned to a major tag
(`actions/checkout@v6`, `actions/upload-artifact@v7`, and so on), not to a
commit. Their authors move the major tag to each new patch, so runtime
updates and bug fixes arrive without edits, while a breaking change still
needs a deliberate `@v6` → `@v7` edit. The one exception is
`gesslar/new-version-questionmark`, pinned to an exact version.

If supply-chain pinning becomes a requirement, replace the major tags with
full commit SHAs.
