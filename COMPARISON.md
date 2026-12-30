# Mt. Sync vs RcloneView — Feature Comparison

*As of 2026-12-17. Mt. Sync 0.9.34, RcloneView 1.7 (November 2026).*

## Verdict

Mt. Sync is still ahead of RcloneView where automation runs without anyone watching. Watch mode,
a real background daemon, and scheduling and auto-mount that cost nothing have no answer in
RcloneView 1.7. RcloneView 1.7 closed part of the gap elsewhere. It now retries jobs. It has a
batch-job system, out of beta and on Plus. It exposes every mount option, with a media-streaming
preset. It imports and exports remotes. It also checks that the flags a user enters are actually
applied.

That last point mattered for Mt. Sync. A check prompted by RcloneView's 1.7 fix found that
Mt. Sync 0.9.33 and earlier had the same class of bug, and a worse one. **Include filters on a job
were ignored when the job ran**, while the Dry Run preview applied them. 0.9.34 fixes this and
brings flag handling level with RcloneView 1.7 (see
[Fixed in 0.9.34](#fixed-in-0934-include-filters-ignored-on-real-runs)). Any public comparison
should name 0.9.34 as the minimum version.

The two products agree on an unusual idea: an rclone GUI should be a two-pane file manager with
folder comparison, mount management and a job scheduler, not a sync-folder applet. No other rclone
frontend attempts that combination. Within it, Mt. Sync goes deeper on unattended automation and
desktop integration. RcloneView goes wider on platforms and providers, and with 1.7 deeper on
mounts and multi-step jobs.

Choose Mt. Sync for a GNOME desktop where syncs must survive the window closing and react to local
file changes. Choose RcloneView for a mixed Windows/macOS/Linux fleet, multi-step batch workflows,
media-server mounts, or where a support contract matters more than the source.

## At a glance

| | Mt. Sync | RcloneView |
| --- | --- | --- |
| Positioning | Native GNOME rclone frontend | Cross-platform rclone frontend |
| Operating systems | Linux | Windows, macOS, Linux |
| Stack | C++23, GTK4, libadwaita | Flutter |
| Licence | GPL v2, source public | Proprietary, freemium |
| Price | Free, every feature | Free tier; Plus $19.80/licence/year (2 devices); Lifetime $99.80 (3 devices) |
| Architecture | GUI plus separate background daemon | Single desktop application with embedded rclone |
| Packaging | deb, rpm, AppImage (bundles rclone 1.75.1, glibc 2.35+), Flatpak, Snap | AppImage, deb, rpm (x86_64 and arm64); bundled rclone |
| Providers | 40+ through rclone | 70+ claimed |
| Config source | Reads existing `~/.config/rclone/rclone.conf` | Reads existing rclone config; import/export on **Plus** |

## Feature-by-feature

"Not documented" means RcloneView's public pages do not mention it, not that it is absent.
**Plus** marks a feature behind RcloneView's paid tier. *(1.7)* marks something added or changed in
RcloneView 1.7.

### Browsing and comparison

| Capability | Mt. Sync | RcloneView |
| --- | --- | --- |
| Two-pane browser, any local/remote mix | Yes | Yes |
| Folder comparison | Yes, via `rclone check` | Yes (free) |
| Comparison grouped by subdirectory | Yes | Not documented |
| Per-side filename, size, modified date | Yes, 7 columns | Not documented |
| Status glyphs for source-only, dest-only, differing, identical | Yes | Not documented |
| Filter comparison results by status | Yes, 5 toggles, free | **Plus** |
| Compare hides filtered-out and empty folders | Hides directory headers with no visible rows | Yes *(1.7)* |
| Act on comparison rows (copy or delete per side) | Yes | Right-click Copy, Move, Sync |
| Sortable columns throughout | Yes | Not documented |
| Breadcrumb navigation and back history | Yes | Not documented |
| Pane swap | Yes | Not documented |
| Drag and drop between panes | Yes, files and folders; Shift+drop moves; drop on a folder row (0.9.35) | Yes, whole directory trees |
| Photo and video preview | Not present | Yes (free) |
| Provider capacity shown per remote | Yes, used/free/total in Remotes list | Yes, storage chart on Remote Manager and explorer remote cards *(1.7)* |
| Clear message for unreadable folders | Yes | Yes, with permission advice *(1.7)* |
| Hide OS system files (`Thumbs.db`, `.DS_Store`, `$RECYCLE.BIN`) | Hidden-file toggle per pane (dotfiles only) | Yes, on by default, also excluded from transfers *(1.7)* |
| Multi-window per connection | Not present | **Plus** |

### Transfers and sync

| Capability | Mt. Sync | RcloneView |
| --- | --- | --- |
| Copy, Move, Sync jobs | Yes | Yes |
| Bi-directional sync (`bisync`) | Yes | Yes |
| One source to many destinations | Not present | Yes (free) |
| Include-pattern filters | Yes (fixed in 0.9.34; ignored on real runs before) | Yes, job filter groups including "System files" |
| Metadata filters (`--metadata-include` etc.) | Not present | Yes *(1.7)* |
| Dry run toggle | Yes, on by default for new jobs | Yes |
| Dry-run preview | Yes, results in Compare window; Run Now sits beside Dry Run in the job dialog | Yes, with a **Run** button in the preview itself *(1.7)* |
| Detect renamed files (`--track-renames`) | Only by typing the flag into extra flags | Toggle on one-way Sync and batch Sync, with warnings *(1.7)* |
| Checksum verification | Yes, per job | Not documented |
| Bandwidth limit | Yes, global and per job | Yes |
| Parallel transfer count | Yes, global and per job | Not documented |
| Arbitrary extra rclone flags | Yes, global and per job; mapped with rclone's own option table, short flags expanded, unusable flags logged as warnings (0.9.34) | Yes; short flags expanded, unknown or no-effect flags warned about *(1.7)* |
| Copy empty directories | Yes | Yes, per batch step |
| Retry a cancelled explorer transfer | Not present (re-run the job) | Yes, skips files already copied *(1.7)* |
| Google Drive daily upload limit (750 GB) | Not handled | Job stops with an explanatory error *(1.7)* |
| Google Drive per-minute quota hint | Yes, with own-client-ID guidance | Own-client-ID notice in Wizard *(1.7)* |

### Mounting

| Capability | Mt. Sync | RcloneView |
| --- | --- | --- |
| Mount remote as local drive | Yes | Yes (free) |
| VFS options | Cache mode only (`off`, `minimal`, `writes`, `full`) | Every VFS option, grouped, with rclone's defaults shown *(1.7)* |
| Media-streaming preset (Plex, Jellyfin) | Not present | Yes: read-only, cache and read-ahead tuned, cache capped to free space *(1.7)* |
| Mount manager | Mount jobs listed in Jobs tab with active state | Table with Status, Source, Mount point, Method, Auto; error reason and **Remount** per row *(1.7)* |
| Auto-mount at startup | Yes, free, via daemon | **Plus** |
| Startup mounts with no network | Checks the remote is reachable first; retries in background; logs DEFERRED | Records failed auto-mounts; marks them *Disconnected* *(1.7)* |
| Fast failure when the network drops | Yes, 15s connect timeout, 3 low-level retries | Not documented |
| Mount liveness checks, stale mount detection | Yes, periodic | Partly: *Disconnected* state for auto-mounts *(1.7)* |
| Hung unmount or busy rclone | Orphan cleanup when a mount request times out | System-unmount fallback (macOS), busy detection, *Restart Embedded Rclone* *(1.7)* |
| Unmount from the UI | Yes | Yes |

### Scheduling and automation

| Capability | Mt. Sync | RcloneView |
| --- | --- | --- |
| Scheduled jobs | Yes, free, full 5-field cron | **Plus** |
| Schedule presets (hourly, daily, weekly, monthly) | Yes | Not documented |
| Live schedule preview | Cron string, plain English, calendar, next 15 runs | Next 10 runs for monthly schedules *(1.7)* |
| Watch mode, sync on local file change | Yes, recursive inotify | Not present |
| Event-storm protection (debounce plus max-wait cap) | Yes, configurable globally and per job | Not applicable |
| No overlapping runs | Yes; a skipped watch trigger runs once the active run finishes | Yes; schedule times passed during a run are skipped *(1.7)* |
| Automatic retry of failed jobs | Yes, configurable count, exponential backoff 2s/4s/8s capped at 60s | Yes, default 3, honours `--retries`/`--retries-sleep`; not for bisync *(1.7)* |
| Retry countdown with cancel | Not present | Yes, in Transfers *(1.7)* |
| Batch jobs (multi-step workflows) | Not present | **Plus**, out of beta: retry from failed step, run in background, templates *(1.7)* |
| Job import/export | Yes, free: pick jobs to export; import asks about existing jobs (skip, copy, replace), turns schedules and watches off, names missing remotes (0.9.37) | **Plus** *(1.7)* |
| Web API for jobs | Not present (IPC is internal) | Yes *(1.7)* |
| Remote control from Slack, Discord, Telegram | Not present | **Plus**; now reports why a job did not start *(1.7)* |

### Background operation

| Capability | Mt. Sync | RcloneView |
| --- | --- | --- |
| Headless daemon independent of the GUI | Yes, `mtsync --daemon` | Not present |
| Jobs keep running with the window closed | Yes | Not documented; batch "Run in background" keeps the app usable, not closable *(1.7)* |
| GUI reconnects to running work on relaunch | Yes, over Unix socket IPC | Not applicable |
| Start at login | Yes, free | **Plus** (auto re-mount) |
| System tray icon | Yes, activity spinner; marked "needs attention" on failure; re-registers after a shell restart | Tray unmount, with failure notifications *(1.7)* |
| Start minimised to tray | Yes | Not documented |

### Monitoring and notifications

| Capability | Mt. Sync | RcloneView |
| --- | --- | --- |
| Live per-job progress: files, bytes, speed, ETA | Yes, from rclone RC | Yes (free) |
| Structured activity log | Yes, last 100 entries, colour-coded; delete rows; retention in days, or off | Yes (free) |
| Start and completion times per transfer | Time column only | *Started at* and *Completed at* columns, kept across restarts *(1.7)* |
| Drill into an entry's full error log | Yes, in-app viewer plus open externally | Error dialog (last 100 lines); *Open log folder* button *(1.7)* |
| Sign-in failure handling | Error hints | Explains rejection, offers *Edit Remote* and *Retry* *(1.7)* |
| Desktop notifications | Yes, 3 independent triggers | Yes, on job completion (free) |
| Email notifications | Not present | Basic free, Smart on **Plus** |

### Setup, security and localisation

| Capability | Mt. Sync | RcloneView |
| --- | --- | --- |
| Guided first-run setup | Welcome dialog | Setup wizard (free); per-protocol WebDAV/SFTP errors *(1.7)* |
| Remote config forms generated from rclone's own option metadata | Yes | Not documented |
| Per-provider branded icons, light and dark | Yes, one shared lookup across all views | Not documented |
| Remote import/export with conflict resolution and undo | Not present | **Plus** *(1.7)* |
| Remote config encryption | Not present | Yes (free) |
| App lock with password | Not present | Yes (free) |
| Synology NAS auto-detect | Not present | Yes (free) |
| Custom rclone binary path | Yes | Connect with external rclone (free) |
| Translated UI | English, French, German, Spanish, Simplified Chinese, Japanese | Not documented; support site in 7 languages |
| Custom themes | Light, dark or follow system; no custom themes | **Plus** |
| AppStream metainfo for software centres | Yes | Not applicable |

## Fixed in 0.9.34: include filters ignored on real runs

Found on 2026-12-17 while comparing against RcloneView 1.7's "ignored flags" fix, and fixed the
same day in 0.9.34. Versions up to 0.9.33 behave as follows:

- **Include patterns.** `src/daemon.cpp` sends a job's include patterns to rclone as
  `_config.Filter`. rclone's RC has no such field and drops unknown `_config` keys without an
  error. Filters belong in `_filter`. Tested against rclone 1.69.3 with
  `rclone rc --loopback sync/copy`: the `_config.Filter` form copied every file, and the `_filter`
  form copied only the matching file.
- **Preview disagrees with the run.** The Dry Run preview runs the rclone CLI with `--include`,
  which works. The preview therefore shows the filtered result, and the real run ignores the
  filter.
- **Data-loss risk.** On a Sync job the real run mirrors the whole source. It can delete destination
  files that the filter should have kept out of scope.
- **Extra and global flags.** The same code converts `--flag-name` to a `FlagName` key in
  `_config`, which leads to three silent failures:
  - Filter flags (`--exclude`, `--max-age`, `--min-size`, …) belong in `_filter` and are ignored.
  - Single-dash flags (`-c`, `-u`) are skipped.
  - Flags with no matching `_config` field (for example `--delete-before`, which rclone stores as
    `DeleteMode`) are ignored.

  None of these produce a warning.

0.9.34 changes four things:

- Include patterns go in `_filter`.
- On startup, Mt. Sync reads rclone's own option table (`options/info`) to find each flag's
  block, field name and type. For rclone before 1.69, it uses a built-in copy of that table.
- Short flags are expanded.
- A flag that can't be applied, such as a backend flag or a mount-only flag, gets a WARNING line in
  the Activity Log.

Before the fix, the include filter deleted an out-of-scope destination file in a test sync. After
it, the file is kept, and bisync honours the filter too. This matches what RcloneView 1.7 shipped
for the same class of problem.

## Where Mt. Sync leads

**Watch mode has no equivalent.** Recursive `Gio::FileMonitor` watching with debounce and a
max-wait cap is unique against RcloneView 1.7 and against every rclone frontend surveyed. Every
competitor runs jobs on a schedule or by hand. 1.7 added a lot, but nothing in this area.

**A true daemon, not an app with a tray icon.** RcloneView is a single desktop application. Its new
"Run in background" keeps the window usable during a batch, but the work still lives in the app.
Mt. Sync splits GUI from execution over Unix socket IPC, so jobs survive the window closing and the
GUI reattaches to work in flight. A Flutter or Tauri competitor cannot add this cheaply.

**Scheduling and auto-mount are free, and the schedule editor is better.** RcloneView keeps job
scheduling and auto re-mount behind the $19.80/year Plus tier, and 1.7 moved batch jobs and
import/export there too. Mt. Sync 0.9.37 added job import/export for free. Mt. Sync gives
scheduling away with a richer editor: presets, per-field clearing, weekday and month grids, and a
live preview showing the raw cron expression, a plain-English description, a marked calendar and
the next 15 run times.

**Unattended mount robustness.** Before mounting, Mt. Sync checks that the remote can be reached
with short timeouts. It retries startup mounts in the background instead of stalling login, fails
fast when the network drops, cleans up mounts whose request timed out, and runs periodic liveness
checks. RcloneView 1.7 spent much of its effort on hung and busy mounts. Mt. Sync handled the
equivalent problems earlier and differently. Neither is clearly ahead on robustness, but Mt. Sync's
daemon design suits unattended mounts better.

**Retries were here first.** Mt. Sync has retried failed jobs with exponential backoff since well
before RcloneView 1.7 made "retry the entire operation" work. RcloneView now has retries with a
visible countdown, so this is no longer a differentiator, only a matter of who got there first.

**Native integration.** GNOME HIG conventions, a single header bar following the desktop's button
layout, system theme, StatusNotifierItem tray, AppStream metainfo, and no webview. Next to a Flutter
app, Mt. Sync looks and behaves like a native application rather than a port.

## Where RcloneView leads

**Platforms.** Windows and macOS are entire markets Mt. Sync does not address, and arm64 Linux
builds ship too. For anyone with a mixed fleet this decides it outright, regardless of features.

**Mount configuration.** Since 1.7, every VFS option has a field, rclone's current value appears in
grey, fields overridden by custom flags are marked, and a media-streaming preset sets Plex- and
Jellyfin-friendly values. Mt. Sync exposes only the cache mode. This is the widest gap 1.7 opened,
and the cheapest to close.

**Applying what the user asked for (until 0.9.34).** RcloneView 1.7 made previously ignored flags
work and warns about the rest. Mt. Sync up to 0.9.33 ignored include filters on real runs and
silently dropped several kinds of extra flag. 0.9.34 closes this (see
[Fixed in 0.9.34](#fixed-in-0934-include-filters-ignored-on-real-runs)), but users on older
packages, including distribution repositories that lag behind, still have the bug.

**Multi-step workflows.** Batch jobs chain Copy, Sync, Check, Delete and Rename steps. They pass
outputs between steps, retry from the failed step, and ship with templates. They are on Plus, but
Mt. Sync has nothing equivalent.

**Credential security and portability.** Remote config encryption and an app lock are in
RcloneView's free tier. Remote import/export with conflict resolution and undo is on Plus. Mt. Sync
has none of these. For a tool holding tokens to a dozen cloud accounts, encryption is still the
gap users are most likely to care about.

**Distribution and discoverability.** RcloneView has a product site in seven languages, versioned
release notes, published pricing, a support channel, and now a mobile companion app. Mt. Sync has
CI-built packages and a GitHub repository.

**Convenience features that demo well.** Photo and video preview, one-source-to-many sync,
retrying a cancelled transfer from the explorer, and Synology NAS auto-detection are all free-tier
and all visible in the first five minutes of use. Drag and drop between panes was on this list
until Mt. Sync 0.9.35 added it.

**Integrations.** Email notifications, a web API for jobs, and Slack/Discord/Telegram remote control
on Plus. Mt. Sync has desktop notifications only, which do not reach a user away from the machine.

**Provider count.** 70+ claimed against 40+. Both numbers come from rclone, so this is a difference
in presentation rather than capability, but it is the number a buyer compares.

## The paywall line

RcloneView's free/paid split is still the most useful competitive fact here, though 1.7 moved more
features onto the paid side that Mt. Sync does not have.

| Behind RcloneView's Plus tier | In Mt. Sync |
| --- | --- |
| Job scheduling and automated execution | Free, with a richer cron editor |
| Auto re-mount on startup | Free, via the daemon |
| Folder comparison with filter | Free, 5 status toggles |
| Batch jobs *(Plus from 1.7, 7-day trial)* | Not present |
| Job import/export *(1.7)* | Free (0.9.37) |
| Remote import/export *(1.7)* | Not present (Mt. Sync uses `rclone.conf` directly) |
| Multi-window per connection | Not present |
| Customisable themes | Light, dark or follow system only |
| Smart email notification | Not present |
| Mobile photo and video backup, streaming | Not present |
| Chat-app remote control | Not present |

Four of the eleven paid features are free in Mt. Sync. Three are the ones a serious user hits
first: scheduling, auto-mount and filtered comparison. The fourth, job import/export, arrived in
0.9.37. The claim *the automation RcloneView sells, Mt. Sync gives away* still holds for
scheduling and mounts. It no longer covers multi-step automation, now that RcloneView's batch jobs
are a finished, paid feature.

## Positioning implications

1. **Ship 0.9.34 before making any public comparison.** The filter fix is what makes Mt. Sync's
   filter and extra-flag claims true. Release it, and tell existing users with filtered Sync jobs
   to check their destinations for files that were removed.

2. **Lead with watch mode.** It is still the only capability in this document with no competitor
   equivalent. It deserves top billing above scheduling, because scheduling is table stakes and
   watch mode is not.

3. **Close the mount-options gap.** Exposing the main VFS options (cache size and age, read-ahead,
   chunk size, read-only, poll interval) and a media-streaming preset is a bounded UI job. It
   neutralises 1.7's most visible addition.

4. **Make the paywall comparison explicit.** Name scheduling, auto-mount, filtered compare and job
   import/export as free. That is concrete, checkable, and lands harder than any adjective.

5. **Close the credential-security gap.** Config encryption and an app lock are in a competitor's
   *free* tier. The keyring integration RClone Manager ships is the obvious reference.

6. **Fix distribution before adding large features.** Mt. Sync is ahead of every open-source rclone
   GUI on capability and behind them on reach. Getting into Flathub proper would do more for
   adoption than batch jobs would.

## Methodology and caveats

The Mt. Sync column is drawn from the project's own `README.md`, `CHANGELOG.md` and source tree at
0.9.34. The include-filter defect and its fix were confirmed by running rclone 1.69.3 directly. The bundled
rclone in the AppImage is 1.75.1 and was not tested separately. The RcloneView column comes from
the vendor's pricing page, interface guide and release notes, including the 1.7 notes. All of that
is vendor self-description, none independently verified.

Four caveats before using this externally:

- **"Not documented" is not "absent."** RcloneView's pages are marketing material and under-describe
  the product's operational depth. The 1.7 notes alone resolved several earlier "Not documented"
  rows in RcloneView's favour (bisync, bandwidth limits, empty directories). Install it before
  publishing any claim that depends on an absence.
- **The 1.7 notes were read partly in summary.** The page was cut off partway through its bug-fix
  list. Fixes from "Explorer, Compare and filters" onward come from a summary, not the full text.
  None of the rows above depend only on that part.
- **Versions move.** RcloneView's download page has previously served different versions for
  different package formats, so treat the version as a snapshot.
- **Pricing was not re-checked for 1.7.** The $19.80/year and $99.80 lifetime figures date from
  October 2026. The Plus status of batch jobs and import/export comes from the 1.7 notes. Re-check
  the pricing page before any public comparison, since this is the claim a vendor is most likely to
  dispute.

### Sources

- [RcloneView v1.7 release notes](https://rcloneview.com/support/release-notes/v1.7)
- [RcloneView pricing and tier features](https://rcloneview.com/src/pricing)
- [RcloneView interface guide](https://rcloneview.com/support/howto/rcloneview-basic/interface-guide)
- [RcloneView two-pane explorer tips](https://rcloneview.com/support/blog/two-pane-explorer-productivity-tips-rcloneview)
- [RcloneView v1.0 release notes](https://rcloneview.com/support/ja/release-notes/v1.0)
- [awesome-rclone client directory](https://awesome-rclone.com/clients-and-guis/)
- [Introducing RcloneView — rclone forum](https://forum.rclone.org/t/introducing-rcloneview-a-gui-front-end-for-rclone/47710)
