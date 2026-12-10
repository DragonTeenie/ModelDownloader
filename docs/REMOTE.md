# QuestSaber remote

The mod includes the QuestSaber remote, so the separate Android app is no longer needed. You pair
the headset once. After that, sabers, notes, walls, songs, playlists and mods sent from
questsaber.com are installed while Beat Saber runs. Queued items are installed the next time you
start the game.

Find it under **Mod Settings → QuestSaber Remote**.

## Modules

| File | Role | Unity? |
|---|---|---|
| `Remote/Safety` | Paths and the game data root. Path normalisation, the `delete file` rules, safe file names, the https host allowlist, and clean error messages. | no |
| `Remote/Semver` | Versions and ranges as qmods use them (`^ ~ = > >= < <=`, wildcards, `,`, `\|\|`; a bare version means `^`). | no |
| `Remote/Protocol` | Tolerant parsing of the server answers, the command whitelist, payload parsing, BeatSaver map and playlist parsing, and request bodies. | no |
| `Remote/State` | Persistent state, written atomically (tmp + fsync + rename) to `Configs/questsaber-remote.json`. | no |
| `Remote/Zip` | Zip listing and extraction with zip-slip protection, a size cap and a file-count cap (kuba--/zip). | no |
| `Remote/QMod` | MBF-compatible qmod install and uninstall. | no |
| `Remote/Http` | HTTPS client: allowlist checked on every redirect hop, system CA store, timeouts, keep-alive, downloads with caps, stall timeout, cancel and deadline. | no |
| `Remote/TaskRunner` | One handler per command. Each returns `TaskResult{ok, error, retryable, …}`. | no |
| `Remote/RemoteService` | Background worker: pairing, adaptive polling, retries, outbox, `mod_sync`. | no |
| `Remote/RemoteGlue` | Scene, pause and focus hooks; settings menu; toasts; SongCore refresh. | yes |
| `UI/RemoteViewController` | The settings screen. | yes |
| `Services::InstallModelFile` | The single model install path, shared by the in-game buttons and the remote. | no |

Threading: `RemoteService` owns one low-priority thread and a condition variable. All network and
disk work for the remote runs there. The game thread only sets flags and reads snapshots. Results
go back to the main thread through `BSML::MainThreadScheduler`.

## Reliability

- **`device_uid`**: 128 random bits from `/dev/urandom`, stored in the state file. It is only
  replaced by **Unlink** (press twice). If the state file is corrupt, the uid is recovered from it.
- **Order per task**:
  1. Whitelist check.
  2. Download to `Mods/QuestSaber/tmp/task-<id>.*`.
  3. Verify: HTTP 200, not empty, length equals Content-Length, opens as a zip or playlist JSON.
  4. Extract to a temp folder.
  5. Atomic rename into place.
  6. Update the model index.
  7. Record the result in the ring buffer and outbox, and save.
  8. Report via `tasks_complete`.
  9. Clean up. Leftovers in tmp and `Packages/<gv>/.tmp-*` are removed at startup.
- **Never twice**: a task id found in the ring buffer (the last 500 tasks) is reported again, not
  run again. A crash between steps 5 and 7 re-runs the task, but every handler is idempotent:
  identical file, existing song folder, same mod version, already deleted.
- **Never lost**: a result stays in the outbox until the server answers 2xx, or a final 4xx such
  as 403.
- **Inbox**: `tasks_pending` marks every task it returns as processing and never returns it again.
  So fetched tasks are saved in the state file (`inbox`) and stay there until they have run. Tasks
  that wait for the menu, or that were cut off by a crash or a level, still run later.
- **Retries**: network errors, 5xx and 429 are retried 3 times after 2, 6 and 18 s plus jitter.
  Other 4xx errors are final. Each task has a 10-minute deadline.
- **Polling**:

  | Situation | Interval |
  |---|---|
  | Activity, or Remote screen opened | 3 s, for 2 min |
  | Menu | 20 s |
  | Level | 60 s |
  | Paused or unfocused | no polling; one poll on return |
  | Errors | backoff 5 to 120 s with jitter |

  It always uses keep-alive, sends `If-None-Match` when an ETag was received, and never runs
  during the loading screens at startup.
- **During a level**: only model downloads up to 5 MB run. Everything else waits for the menu.
  Larger work that is already running is cancelled cleanly and runs again later.

## Server contract as implemented

Base URL: `https://questsaber.com/assets/php/api/`. No other QuestSaber endpoints are used.

| Endpoint | Request | Answers seen (probed 2026-12-08) |
|---|---|---|
| `pairing_register.php` | POST **form** `device_uid` (a JSON body gives 400 "device_uid is required") | `{"success":true,"code":"6VJSAH","expires_at":"2026-12-08T19:50:48+00:00"}` |
| `pairing_status.php` | GET `?device_uid=` | unclaimed: `{"connected":false,"code_claimed":false}` |
| `pairing_close.php` | POST JSON `{"code":…}` | `{"success":true}` |
| `tasks_pending.php` | GET `?device_uid=` | unknown device: 404 `{"error":"Unknown headset. Please re-pair your headset."}` |
| `tasks_complete.php` | POST JSON `{device_uid, task_id, success, error_message}` | unknown task or device: 403 `{"error":"Task not found or does not belong to this headset"}` |
| `mod_sync.php` | POST JSON `{device_uid, mod_state, bs_version, installed_files, app_version}` | unknown device: 404 `{"error":"Headset not found with device_uid: …"}` |

The parser assumes these field names. Anything else is ignored.

- **pairing_register**: `code` or `pairing_code`. Expiry from `expires_at` (ISO 8601 or unix time) or `expires_in`.
- **pairing_status**:
  - linked: `connected`, `paired` or `linked`;
  - code claimed: `code_claimed` or `claimed`, or `status`/`state` set to `claimed`;
  - expired: `code_expired` or `expired`;
  - account names: arrays `accounts`, `users`, `linked_accounts`, `linked_users`, `usernames` or `owners` (strings, or objects with `username`, `display_name` or `name`), or a single `username` or `user`.
- **tasks_pending**:
  - the task list: `tasks`, `data`, `pending` or `items` (also `data.tasks`), or a top-level array;
  - per task: `id` or `task_id`; `command`, `cmd` or `action`; `payload` as an object or a string; `priority`; `created_at`;
  - `{"success":true}` without a list means "no tasks".

The first raw answer of each endpoint is logged once at debug level. The pairing code is masked to
its last 2 characters and the device id is replaced.

## Commands

| Command | Handler |
|---|---|
| `install saber\|cyoob\|box\|wall <id>` | `download_model.php?saber_id=<id>&type=saber\|cyoob\|box`, through `InstallModelFile`. The name comes from `target_name`, then Content-Disposition, then `name`/`title`. |
| `install song <key>` | `api.beatsaver.com/maps/id/<key>`, then `versions[0].downloadURL`, unpacked to `Mods/SongCore/CustomLevels/<key> (<song> - <mapper>)/`. Needs SongCore (optional dependency). |
| `install playlist <id\|url>` | An `https://` URL, or `api.beatsaver.com/playlists/id/<id>/download`, saved to `Mods/PlaylistManager/Playlists/`. Missing songs are downloaded from BeatSaver too (installed ones are skipped), unless the task says `download_missing: false`. |
| `install qmod <url>` | See *QMods* below. |
| `uninstall qmod <mod-id>` | See *QMods* below. |
| `delete file <path>` | Only inside `/sdcard/ModData/com.beatgames.beatsaber/`. Not in `Modloader/` or `Packages/` (use `uninstall qmod`), not the protected folders themselves, no `..`, no parent folder that leads outside through a symlink. Whole folders only inside CustomLevels, CustomModels or Playlists. |
| `delete model <id>` | Uses the model index (`saber:<id>` → path). Optional `payload.type`. |

## QMods

The mod follows ModsBeforeFriday's `mod_man`:

- The qmod is extracted to `Packages/<gameVersion>/<id>_v<version>/`.
- `modFiles` go to `Modloader/early_mods`, `lateModFiles` to `Modloader/mods`, `libraryFiles` to
  `Modloader/libs` (file name only), and `fileCopies` to their destination.
- Dependencies are installed first, recursively, using `downloadIfMissing` with a semver range
  check.
- Upgrading checks that mods depending on this one still accept the new version.
- On uninstall, libraries still used by another mod are kept. The package stays, so MBF shows the
  mod as disabled.

Additional rules:

- `packageVersion` must equal the game version.
- If the same or a newer version is installed, the task succeeds without changes.
- `fileCopies` must stay inside the game data folder.
- These are never uninstalled: this mod; the core mods `scotland2`, `beatsaber-hook`, `bsml`,
  `custom-types`, `songcore` and `paper2_scotland2`; or a mod that another installed mod requires.
- Changes take effect after a restart. The mod never restarts the game. It shows "Restart Beat
  Saber to apply N mod changes" (there is no "Restart now" button, because no safe method exists).
- Mod installs can be switched off with the **Allow remote mod installs** setting (on by default).
