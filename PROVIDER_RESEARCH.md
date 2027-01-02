# Provider research: Dropbox, OneDrive, Google Drive, Nextcloud

*Researched 2026-12-16 against `dev` @ 45948c1. Latest rclone: v1.76.1 (2026-12-09).*

## Summary

Mt. Sync can already connect to all four providers through its generic rclone remote form. Dropbox, OneDrive and Google Drive sign in with the **Authorize** button. Nextcloud connects through the `webdav` backend. Two changes that take effect on **1 April 2027** matter more than any new feature:

1. **OneDrive for Business and SharePoint will stop working with rclone versions older than v1.76.** Microsoft is retiring pre-authenticated ("tempauth") URLs. Mt. Sync currently ships:
   - **v1.68.2** in Flatpak and Snap
   - **v1.75.1** in the AppImage

   Users of the `.deb` package get whatever rclone their distro has; Debian has v1.69.3. All of these are too old.
2. **Google will heavily rate-limit rclone's built-in Drive client ID.** The plan to retire the ID was dropped in Nov 2026, so it keeps working but slowly. Anyone who uses Drive seriously will need their own client ID, and Mt. Sync does nothing to help with that today.

**Recommended order of work**

1. Ship rclone ≥ v1.76.1 in every package, and warn in the app when the system rclone is too old. *(Size S, urgent.)*
2. Help Google Drive users set up their own client ID. *(Size S–M, urgent.)*
3. Ask the user rclone's setup questions instead of silently taking the defaults. This fixes OneDrive drive selection and Google shared drives. *(Size M.)*
4. Add a Nextcloud preset and icon. *(Size S.)*
5. Add error hints per provider. *(Size S–M.)*
6. Add a quick-connect wizard. *(Size M–L.)*
7. Add a Dropbox-client-style "sync folder" mode. *(Size L.)*

---

## Current state in Mt. Sync

| Area | Where | Behaviour |
|---|---|---|
| Provider picker | [backend_edit_view.cpp:94](src/views/backend_edit_view.cpp#L94) | A searchable combo box of every rclone backend, about 70 of them. Form fields are generated from rclone's option metadata. |
| OAuth | [rclone_cli.cpp:263](src/rclone/rclone_cli.cpp#L263), [backend_edit_view.cpp:428](src/views/backend_edit_view.cpp#L428) | Runs `rclone authorize <backend> [client_id client_secret]` and reads the token from the output. Uses the form's `client_id`/`client_secret` fields when the user has filled them in. |
| OAuth detection | [rclone_types.hpp:53](src/rclone/rclone_types.hpp#L53) | A provider counts as OAuth if it has a `token` option. |
| Setup questions after sign-in | [rclone_cli.cpp:193](src/rclone/rclone_cli.cpp#L193) `continue_config` | Answers every `--non-interactive` question automatically with rclone's default or its first example. The user never sees OneDrive's drive-type and drive choice, or Google's "Shared Drive?" question. |
| Error hints | [error_hints.cpp:26](src/rclone/error_hints.cpp#L26) | A single Google Drive hint, for rate limits on the built-in client ID (project `202264815644`). |
| Provider icons | `data/provider-icons/`, [backend_edit_view.cpp:292](src/views/backend_edit_view.cpp#L292) | Dropbox, OneDrive and Drive have icons. There is no Nextcloud or WebDAV icon. |
| Bisync | [daemon.cpp:615](src/daemon.cpp#L615) | Resyncs automatically when no baseline exists, and has a force-deletes option. It doesn't appear to set `resilient`, `recover`, `max-lock` or `conflict-resolve`. |
| RC daemon | [rclone_rc.cpp:164](src/rclone/rclone_rc.cpp#L164) | `rcd --rc-no-auth --rc-addr localhost:5571`. **Unaffected** by v1.76.1's new rule that rejects unauthenticated loopback requests unless the Host is an IP or `localhost`. |
| Bundled rclone | [fetch-rclone.sh:12](packaging/appimage/fetch-rclone.sh#L12), [com.mtsync.MtSync.yml:42](packaging/com.mtsync.MtSync.yml#L42), [snapcraft.yaml:52](snap/snapcraft.yaml#L52) | AppImage 1.75.1, Flatpak 1.68.2, Snap 1.68.2. |

---

## Per-provider findings

| | Dropbox | OneDrive | Google Drive | Nextcloud (WebDAV) |
|---|---|---|---|---|
| Sign-in | OAuth | OAuth | OAuth | Username + **app password** (no OAuth in rclone) |
| Built-in client ID | Shared by all rclone users; no stated limit | Shared; "you might see throttling" | Shared; **heavily rate-limited from 2027-04-01** | n/a |
| Own client ID | Optional | Recommended for heavy use; Business needs a tenant app | **Strongly recommended** | n/a |
| Setup questions after sign-in | None (Team Folders reached via `remote:/`) | Drive type (personal / business / SharePoint site / search), then pick a drive → `drive_id`, `drive_type` | Shared Drive? → `team_drive`; scope; "use shared client_id anyway?" (default **No**, rclone ≥ 1.75) | `url`, `vendor=nextcloud`, `user`, `pass` (must be obscured) |
| Hash | Dropbox content hash | QuickXorHash | MD5 / SHA1 / SHA256 | SHA1 (server calculates it with `vendor=nextcloud`) |
| Mod-time | R/W (setting it = re-upload) | R/W, 1 s | R/W, 1 ms | R/W via `X-OC-Mtime` |
| Case-insensitive | Yes | Yes | No | No |
| Duplicate names | No | No | **Yes** (`rclone dedupe`) | No |
| Limits | Purge fails > ~10k files/dir | 250 GiB/file, 400-char path; refresh token expires after 90 days unused | ~10 TPS per client ID (quota shared across all users of the built-in ID) | Chunk size up to the server's max chunk size (raise it to 1 GB) |
| Throttling | `too_many_requests` → 15–300 s waits unless `batch_mode=sync` (default) | 429/503 with `Retry-After`; SharePoint throttles per tenant, even at `--tpslimit 3` | 403 `rateLimitExceeded` / `userRateLimitExceeded` (wait 24 h) | Server-dependent; none documented |

### Dropbox
- Business accounts: `remote:` is the user's personal folder and `remote:/` shows Team Folders. An own app needs "Full Dropbox" access to reach Team Folders.
- Batch mode: the default `sync` with `--transfers 32–64` is the recommended speed-up for many small files. `async` skips status checks, so it should be followed by `rclone check`.
- Paper docs are exported as `html,md` and can't be imported. Bisync example filters exclude `.dropbox.attr` and `desktop.ini`.

### OneDrive
- **v1.76 requirement:** rclone older than v1.76 will fail downloads, chunked uploads and server-side copies on Business and SharePoint from 2027-04-01. Personal accounts aren't affected. v1.76+ works with existing configs, except the client-credentials flow that uses a client secret.
- **Versions:** OneDrive creates a new version whenever rclone overwrites a file *or sets its mod-time*. On Business accounts that uses up quota. `--onedrive-no-versions` deletes old versions, so it should only be an explicit opt-in.
- Deleted files go to the recycle bin; `--onedrive-hard-delete` bypasses it.
- SharePoint changes Office files after upload, so syncing them needs `--ignore-size --ignore-checksum`.
- Listing is much faster with `--onedrive-delta`.
- In rclone v1.75.1, a failed drive listing falls back to entering a drive ID by hand. Mt. Sync's automatic default-answering would hide that fallback too.

### Google Drive
- **Client ID timeline** (from the rclone forum thread):
  - Jul 2026: retirement announced.
  - Sep 2026: Google went silent.
  - 26 Nov 2026 (final plan): the built-in ID stays but is "heavily rate limited from 1st April 2027". The maintainer's advice is still "make your own client_id".
  - Existing remotes switch to their own ID with `rclone config reconnect`.
- Google Cloud projects start in "Testing" status, and their sign-ins can expire after 7 days until the project is published. This is the main stumbling block in user guides; it's not confirmed in Google's own docs.
- `drive.file` scope: rclone only sees files created with the same client ID. It works under Google Advanced Protection, where the full scope is refused.
- Google Docs export as docx/xlsx/pptx/svg and list with size −1. Bisync supports them since v1.66; `--drive-skip-gdocs` hides them.
- Shortcut caveat: `rclone remove` and mounts delete the *target* folder's contents.
- Google Photos is now Tier 5 (deprecated) in rclone. Don't build on it.

### Nextcloud
- URL: `https://HOST/remote.php/dav/files/USERNAME/`. A missing `remote.php` gives 405 errors, a common forum issue.
- `vendor=nextcloud` turns on chunked uploads (`nextcloud_chunk_size`, 10 MiB), server-side SHA1 and mod-time.
- Users with 2FA or SSO **must** use an app password.
- Nextcloud's **Login Flow v2** (`POST /index.php/login/v2` → open the login URL in a browser → poll for the app password) would give Mt. Sync an OAuth-like "Sign in" button. rclone doesn't do this itself, so Mt. Sync would make those three HTTP calls itself.
- rclone's integration test `TestWebdavNextcloud` is listed under bisync known issues, so test bisync against Nextcloud before advertising it.

### Bisync (all providers)
rclone's suggested robust setup is `--resilient --recover --max-lock 2m --conflict-resolve newer`, and the first run should be `--resync --dry-run`. Recent fixes:
- v1.76.0: an endless retry loop on skipped files; `--max-delete` now understands `--track-renames`
- v1.76.1: an empty lock file now counts as expired

---

## Gaps

1. **rclone versions are too old** for OneDrive Business after 2027-04-01, in every package.
2. **No minimum-version check.** `.deb` users get no warning about an old system rclone.
3. **Drive client ID is hidden.** The fields exist, but nothing explains why they're needed or links to a guide before the user signs in. Only the error hint does that, after something has already failed.
4. **Possible bug with rclone ≥ 1.75:** Drive's "Continue using the shared client_id anyway?" question defaults to **No**, and `continue_config` takes defaults. Creating a Drive remote without a client ID may fail or loop until `kMaxConfigSteps` runs out. *Needs checking with rclone 1.76.1.*
5. **Setup questions answered silently.** OneDrive always gets the first drive offered. Google shared drives can't be chosen during setup.
6. **Nextcloud setup is unfriendly:** no preset, no icon, the URL must be typed by hand, and the app-password requirement isn't explained.
7. **No reconnect flow** for expired tokens (OneDrive after 90 days unused, Google "Testing" projects after 7 days).
8. **Error hints cover only one case:** Drive's rate limit.

---

## Options

| # | Option | What | Effort | Value | Risk |
|---|---|---|---|---|---|
| A | **Bump rclone + version check** | Bump all three packages to v1.76.1. Read rclone's version on startup via RC `core/version`; if it's < 1.76, show a banner on OneDrive Business/SharePoint remotes. | S | Critical | Low. Flatpak and Snap jump 1.68 → 1.76, so run a full regression pass. |
| B | **Drive client-ID help** | For `drive`, add a row above Authorize: "Use your own Google client ID (recommended)", with a link to rclone's guide and a note about the Testing-status expiry. Add a "Reconnect" action that re-runs Authorize with new IDs on an existing remote. Fix gap 4. | S–M | High from April 2027 | Low |
| C | **Interactive setup questions** | In `continue_config`, ask the GUI instead of taking defaults. Show `Option.Help` and a list of `Option.Examples` (or a text entry) in a dialog, then continue with `--result`. Keep auto-answers only for `config_refresh_token` and `config_is_local`. | M | High. Fixes OneDrive drives and Drive shared drives, and covers future rclone setup questions. | Medium. The callback chain becomes async UI. |
| D | **Nextcloud preset** | A "Nextcloud" entry in the provider list that maps to `webdav` with `vendor=nextcloud` locked. Fields: server URL, username, app password; the path is built automatically. Add an icon. Optionally add a Login Flow v2 "Sign in" button. | S (+M for Login Flow) | Medium–High | Low. Login Flow v2 needs HTTP polling, and libsoup is likely already a dependency. |
| E | **Error hints per provider** | Extend [error_hints.cpp](src/rclone/error_hints.cpp) for: OneDrive 429 / `activityLimitReached` → lower transfers or use own client ID; Dropbox `too_many_requests`; Nextcloud 405 → missing `remote.php`; `invalid_grant` / expired token → Reconnect; OneDrive `tempauth` failures → upgrade rclone. | S–M | Medium | Low |
| F | **Quick-connect wizard** | A first screen of tiles (Dropbox / OneDrive / Google Drive / Nextcloud / "Other…" → today's form). Each tile asks only what it needs, then runs B/C/D underneath. | M–L | High for new users | Low, once B–D exist |
| G | **Per-provider defaults** | Suggested job flags by remote type: Drive bisync `--drive-skip-gdocs`; SharePoint Office files `--ignore-size --ignore-checksum`; Dropbox `--transfers 32` with batch mode; OneDrive `--onedrive-delta`. Shown as suggestions in the job's Advanced section, never applied silently. | S–M | Medium | Low |
| H | **"Sync folder" mode** | A Dropbox-client-like toggle: a local folder ↔ remote root, using bisync plus watch plus a cron fallback. Uses rclone's robust flag set (`resilient`, `recover`, `max-lock 2m`, `conflict-resolve newer`) and a first-run `--resync --dry-run` preview. | L | High, a headline feature | Medium–High: bisync edge cases, Nextcloud's known issues, conflict UX |

### Recommendation
- **Before April 2027:** A, B and E's token/upgrade hints. They are small and stop existing users' remotes breaking.
- **Next:** C, then D. C gives the most benefit for its size. D is quick to do and Nextcloud users ask for it.
- **Then:** F as a front end over B–D.
- **H** is a separate project, built on G's defaults.

---

## Sources

- rclone docs: [Dropbox](https://rclone.org/dropbox/) · [OneDrive](https://rclone.org/onedrive/) · [Google Drive](https://rclone.org/drive/) ([own client ID](https://rclone.org/drive/#making-your-own-client-id)) · [WebDAV](https://rclone.org/webdav/) · [Bisync](https://rclone.org/bisync/) · [Overview](https://rclone.org/overview/) · [Changelog](https://rclone.org/changelog/)
- [rclone forum: Google Drive and Google Photos users – ACTION REQUIRED](https://forum.rclone.org/t/google-drive-and-google-photos-users-action-required/54005/) (final plan posted 2026-11-26)
- [rclone forum: SharePoint throttling](https://forum.rclone.org/t/throttling-of-rclone-with-sharepoint-saga-continues/29874) · [OneDrive pacer sleep](https://forum.rclone.org/t/onedrive-rclone-getting-throttled-and-pacer-sleep-time-skyrockets-to-5m/26815?page=2) · [Nextcloud 405](https://forum.rclone.org/t/nextcloud-remote-405-method-not-allowed/52688)
- Microsoft: [Avoid getting throttled in SharePoint Online](https://learn.microsoft.com/en-us/sharepoint/dev/general-development/how-to-avoid-getting-throttled-or-blocked-in-sharepoint-online)
- Nextcloud: [Login Flow](https://docs.nextcloud.com/server/latest/developer_manual/client_apis/LoginFlow) · [Accessing files using WebDAV](https://docs.nextcloud.com/server/stable/user_manual/en/files/access_webdav.html)

*Caveats: the OneDrive "Pre-authenticated URLs" and "Limitations" details, and changelog entries before v1.75, come from fetched summaries rather than verbatim text. Re-read those pages before relying on the exact wording. Local spot check: `rclone help backend …` on v1.69.3 confirmed the option names used above.*
