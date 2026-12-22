# Apple Silicon release handoff

**Merging this code leaves Mac publishing off.** For a safe test, run
[Mac checks](../.github/workflows/macos.yml). It has read-only repository
access and publishes no application, artifact, tag, release or feed.
Do not use **Release** as a dry run. Its existing Windows job publishes
to the shared server and the Linux job uploads to the release.

## How the jobs fit together

- **Mac checks** runs on a hosted Apple Silicon runner on branch pushes,
  pull requests and manual runs. It builds native Rust programs, runs the
  launcher, core and ISO builder test suites and checks signed packaging
  with a stand-in game. It also tests the attachment script against a fake
  GitHub CLI. No private build inputs or Apple account are involved.
- The optional **macos** job in [Release](../.github/workflows/release.yml)
  runs only in `rinkside15/Rinkside` after the Windows job succeeds, on a
  version tag or a manual release from master. It uses a separate
  [GitHub-hosted arm64 runner](https://docs.github.com/en/actions/reference/runners/github-hosted-runners)
  with Xcode. The existing Windows runner needs no Mac tools.
- The job stamps the tag version, for example `0.33.14`, into the game ticket
  check, payload manifest and both app bundles before compilation. Sparkle
  compares the numeric bundle build (`Release` run number × 1000 + attempt).
  Preserve that sequence when replacing the workflow. Only release newer
  gameplay versions with fresh tags. Do not republish old versions.
- Mac updates use a single ZIP containing the launcher, native installer
  and Metal game. No changes to the community service, match servers, other
  platforms' update channels, roster sync or picture packs are needed.

## Prepare a private build

1. In upstream Actions settings, protect master and release tags and create
   the `mac-release` environment. Limit deployments to those refs and
   trusted maintainers. Review workflow and build-script changes before
   allowing access to private inputs or signing keys. Use only approved
   inputs on a hosted runner. No fork or pull request needs these secrets.
2. Set environment secret `MAC_INPUTS_URL` to a private HTTPS download
   and variable `MAC_INPUTS_SHA256` to its lowercase SHA-256. The URL must
   remain valid until the Mac job starts. The ZIP root contains only the
   following regular files, with symlinks dereferenced.

   ```text
   default.xex
   metal/converter/include/*.h
   metal/converter/lib/libmetalirconverter.dylib
   metal/dxc/dxc/Support/WinAdapter.h
   metal/lib/libdxilconv.dylib
   ```

   Include the converter's companion headers. See the [build prerequisites](macos.md#build).
   The build checks the supported executable hash separately. Never commit
   the ZIP, ISO, generated code, player files or signing material. The ISO
   installer stays in the launcher.
3. Set **repository variable** `MAC_BUILD_ENABLED=true`. Leave
   `MAC_PUBLISH_ENABLED` unset. At the next intended upstream release
   the Mac job builds the game and tools, rehearses on a disposable copy
   and discards it. This mode affects only the Mac job. For local checks
   use the [offline instructions](macos.md#fork-checks).

## Prepare distribution separately

Local builds are for local use only. Keep publishing off until maintainers
approve distribution of all bundled components, including the recompiled
game and converter libraries. If any component cannot ship, change the
packaging and retest before enabling distribution.

In the protected environment, provision the following for the release team.

| Name | Type | Value |
|---|---|---|
| `MAC_CERT_P12` | Secret | Base64 of a password-protected Developer ID Application certificate and private key |
| `MAC_CERT_PASSWORD` | Secret | Password for that P12 |
| `MAC_NOTARY_P8` | Secret | Base64 of the App Store Connect team API key file |
| `MAC_NOTARY_KEY_ID`, `MAC_NOTARY_ISSUER` | Secrets | Corresponding key and issuer IDs |
| `MAC_UPDATE_PUBLIC_KEY` | Variable | Base64 Ed25519 public key generated for the Mac app |
| `MAC_UPDATE_PRIVATE_KEY` | Secret | Matching base64 32-byte signing seed, distinct from Apple credentials |

Use [Sparkle's signing tools](https://sparkle-project.org/documentation/)
to create the persistent key pair on a trusted Mac. Keep a backed-up copy
outside Actions. Never use a rehearsal key. The framework download is
versioned and checksum-pinned in `tools/release/macos/sparkle.sh`.

Before enabling publication, verify Developer ID signing, notarization,
Gatekeeper, a real upgrade between two builds in an isolated environment,
the install path, saved games and online play with a matching Windows
client. The rehearsal verifies signatures and the restored bundle. It
does not contact Apple, perform a live swap or exercise gameplay.

Only when ready, set repository variable `MAC_PUBLISH_ENABLED=true` as well.
The release job signs nested executables first, notarizes and staples the
launcher, validates the signing key and signs the archive and XML. The
attachment step checks that the latest stable GitHub release matches
the tag and commit, then uploads the ZIP before the feed. It never creates
a release or overwrites an asset. No personal access token is needed.
If interrupted after uploading the ZIP, review the partial release before
retrying. A retry will refuse to overwrite the existing file.

## Player behavior

Existing local builds have no update key. Players install the first official
signed **RinkSide Launcher.app** in Applications once. From there, the
launcher uses its automatic update setting and manual check button.
[Sparkle](https://sparkle-project.org/documentation/customization/) verifies
the signed feed, bundle ID and archive. The launcher asks Sparkle to defer
relaunch during a game, installation or game-file job. macOS or Sparkle
may ask for confirmation. The disc installation and saves remain separate.

The feed is `https://github.com/rinkside15/Rinkside/releases/latest/download/rinkside-macos.xml`.
It is unavailable between the Windows release and the Mac upload, and
whenever the latest stable release has no Mac assets. Retry after the
Mac job finishes. A Windows-only server deployment or branch push does
not create a Mac update. To halt future uploads, turn off
`MAC_PUBLISH_ENABLED`. This leaves previously published downloads intact.
