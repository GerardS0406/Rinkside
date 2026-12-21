# RinkSide Launcher for Apple Silicon

This branch runs the Tauri launcher, Rust installer and Metal game natively on
Apple Silicon with macOS 15 or later. The local build uses the same community
service, accounts, friends and game tickets as RinkSide on Windows.

## Install and play

1. Open **RinkSide Launcher**. A new player starts on **Install**.
2. Under **Your game disc**, click **Browse** and select your own raw Xbox 360
   NHL Legacy ISO. Under **Install location**, choose an empty folder on a
   drive with at least 24 GB free.
3. Click **Install**. Keep the app open while it checks the disc, copies the
   files and unpacks the archives. The launcher saves the location after
   success, opens **Play** and checks for new rosters. The ISO stays unchanged.
4. Choose **Play offline** or sign into RinkSide to play online. For online
   play use the current roster. Classic rosters are for offline play.

On first start, the launcher can link the standalone Mac game's saved folder.
It creates its own mod directory and leaves the original game data in place.
Keep the source drive connected. For a separate installation, use **Install**
and choose another empty destination. To select an existing installation, put
the parent of the `game` directory in **Install location** and click
**Use that folder**. It must contain the disc files and unpacked database.
An interrupted installation has a `.nhl-legacy-install.incomplete` marker.
Retry in an empty folder.

## Friends and invites

Add the other account under **Friends** and have the other player accept.
Both players must start the game online. At team selection in **Online
Versus → Play a Friend**, press **F1**, **Fn-F1** or **⌘I** on Mac, then
click **Invite**. The recipient can accept or decline the floating invitation
in the game. Use **Refresh** if the friendship was just added.

The launcher stores its own session and configuration in
`~/Library/Application Support/RinkSide Launcher`. Sign-in and game ticket
requests to the community service include the same hashed device identifier
as the standalone Mac client. A private pipe carries the session to the
native entry point. Only the game ticket goes to the game process. The
companion handles community chat. Saves stay under the existing RinkSide Mac
profile. Use the standalone app for private servers.

## Updates

The launcher synchronizes rosters and picture packs separately from the app.
Local builds check compatibility and require a rebuild for new executables.
Only a distribution build with the signed Mac updater offers **Update
automatically** in **Settings**. It checks at startup and periodically,
downloads signed updates and lets you finish playing before restarting.
Use **Check for updates** to check manually. The launcher, installer and
game update together. Keep your separate installation and saves in place.

## Build locally

Use Apple Silicon, Xcode with command line tools, Rust 1.92 or newer and a
matching [native game build](../../documentation/macos.md) from this checkout.
The full Mac build includes the launcher. To test and repackage only the launcher
from the repository root, run

```sh
cd launcher
cargo test --locked -p rinkside-core -p nhl-legacy-builder -p rinkside
bash build-macos.sh
```

The script checks the game signature, architecture and release, builds the
launcher and installer and prints the locally signed app path. Copy that app
to Applications. Keep the app local. It embeds your own game build.
The source tree contains no disc or game binary.

For a clean UI test, run the built launcher's `Contents/MacOS/rinkside` with
`RINKSIDE_CONFIG_DIR` pointing at an empty test directory. Follow the Install
steps above and confirm **Play offline** starts the Metal game. Check that a
second launch remembers the installation. Test invitations in both directions
with a Windows player on the same release before claiming cross-platform play.
