# Model Downloader

Browse and install custom sabers, notes and walls from [QuestSaber.com](https://questsaber.com) in-game.

A Beat Saber Quest mod (Scotland2, **Beat Saber 1.40.8_7379**) that adds a **QuestSaber Models**
button to the Mods menu. Pick Sabers, Notes or Walls, search by name, tag or creator, sort by
newest, most downloaded or most liked, and install with one click. Your type, sort and search are
remembered. Files go where [Custom Models](https://github.com/Metalit/CustomModels) looks for them:

| Type | Extension | Folder |
|---|---|---|
| Sabers | `.whacker` | `/sdcard/ModData/com.beatgames.beatsaber/Mods/CustomModels/Sabers/` |
| Notes | `.cyoob` | `/sdcard/ModData/com.beatgames.beatsaber/Mods/CustomModels/Notes/` |
| Walls | `.box` | `/sdcard/ModData/com.beatgames.beatsaber/Mods/CustomModels/Walls/` |

Custom Models rescans these folders whenever you open its tab, so new models show up right away.

Custom Models (`custommodels` ^1.2.1) is a dependency, so ModsBeforeFriday installs it if needed.

## QuestSaber remote

This replaces the separate QuestSaber Android app. Open **Mod Settings → QuestSaber Remote**,
press **Get link code**, and enter the code on questsaber.com (headset icon, top-right). After that,
sabers, notes, walls, songs (needs SongCore), playlists (needs PlaylistManager) and mods sent from
the site are installed while Beat Saber runs. Queued items are installed the next time you start the game.
Nothing pops up during a level, and mod changes take effect after a restart. See
[docs/REMOTE.md](docs/REMOTE.md) for the design, the server contract and the safety rules.

## Installing

Download `ModelDownloader.qmod` from the latest release and install it with ModsBeforeFriday
(**Upload Files**). It needs Beat Saber 1.40.8_7379.

If you tried a test build from before 1.0.0, it was called **QuestSaber Model Downloader**
(`questsaber-modeldownloader`). Remove that one first, or both will load. The browser settings
(type, sort, search) and remote toggles start fresh; the remote link to questsaber.com is kept.

## Building

Requirements: [QPM](https://github.com/QuestPackageManager/QPM.CLI), CMake, Ninja, and either
PowerShell or a POSIX shell with Python 3.

```sh
qpm restore
qpm ndk resolve -d     # downloads the NDK version from qpm.json if needed
sh build.sh            # or: pwsh ./build.ps1
sh createqmod.sh       # or: pwsh ./createqmod.ps1 ModelDownloader
```

This produces `ModelDownloader.qmod`. Install it with ModsBeforeFriday (**Upload Files**),
or copy `build/libmodeldownloader.so` with `pwsh ./copy.ps1`. Logs:
`adb logcat | grep ModelDownloader`.

## Tests

The Unity-independent parts (JSON parsing, URL building, file name sanitising, search/sort, WebP
decoding) have host tests:

```sh
sh tests/run.sh            # offline unit tests
sh tests/run.sh --online   # plus an integration test against the live QuestSaber API
```

The remote tests cover path and host safety, semver, protocol parsing, the command whitelist, state
persistence, zip-slip protection and qmod install/uninstall in a fake game folder.

The integration test only uses endpoints without a download counter (lists, thumbnails, creator
lookup, alternative downloads and a 404 for a non-existent id). It also requests a pairing code
and closes it again, and checks that an unknown device falls back to "not linked". Remote model
installs go through `download_model.php`, which counts downloads, so they only run with
`QS_COUNTED_DOWNLOADS=1`.

## Layout

- `src/Core` – models, JSON parsing, URLs, file names, filtering/sorting, WebP decoding (no Unity)
- `src/Services` – list download with ETag cache, installer (`.part` + rename), creator cache,
  image worker pool (no Unity)
- `src/Utils/WebUtils.cpp` – libcurl wrapper for the browser lists and images
- `src/Remote` – the QuestSaber remote (see docs/REMOTE.md); everything except `RemoteGlue.cpp`
  is Unity-free and host tested
- `include/zip` – kuba--/zip (miniz) as a submodule, for songs, playlists and qmods
- `src/UI` – flow coordinator, list view, detail view, shared main-thread state and sprite cache,
  and the Remote settings screen
- `include/libwebp` – libwebp (decoder only) as a submodule: QuestSaber serves WebP thumbnails and
  Unity can only decode PNG/JPG

## Credits

Based on [SongDownloader](https://github.com/darknight1050/SongDownloader) by darknight1050,
EnderdracheLP, Metalit and contributors. Models are hosted by [QuestSaber](https://questsaber.com);
they are loaded in-game by [Custom Models](https://github.com/Metalit/CustomModels) by Metalit.
WebP decoding by [libwebp](https://chromium.googlesource.com/webm/libwebp).
