# Outstanding Issues

Problems noticed on 2026-12-25 while taking screenshots for the website.

**Status, 2026-12-25:** issue 5 is fixed in 0.9.41. Issues 1–4 and 6 are fixed in 0.9.42. Issue 7 needs no code change. The website advice and screenshots below apply until 0.9.42 is released.

Behaviour was seen in the installed Mt. Sync 0.9.38 with rclone 1.69.3. Source references are to the MtSync repo at commit `0914354` (0.9.40). 0.9.40 itself was not run.

| # | Issue | Where | Affects the website? | Status |
|---|-------|-------|----------------------|--------|
| 1 | Per-job bandwidth limit has no effect | App | Yes, don't advertise it | Fixed in 0.9.42 |
| 2 | Default bandwidth limit is never used | App | Yes, don't advertise it | Fixed in 0.9.42 |
| 3 | Finished jobs under-report files and bytes | App | Slightly, visible in the jobs screenshot | Fixed in 0.9.42 |
| 4 | "Start Up & Shut Down" heading is missing | App | Slightly, visible in the settings screenshot | Fixed in 0.9.42 |
| 5 | Selected tab is hard to read in light mode | App | Slightly, visible in the light screenshot | Fixed in 0.9.41 |
| 6 | MARKETING.md doesn't match the app | Docs | Yes, the plan already corrects it | Fixed |
| 7 | Your `rclone rcd` process stopped | This computer | No | Running again; cause unknown |

## App

### 1. Per-job bandwidth limit has no effect

- **Seen:** a copy job limited to `6M` moved 436.7 MB in about one second.
- **Cause:** the daemon sends the limit as `BwLimit` inside `_config` (`src/daemon.cpp:618`), and rclone ignores it there. Calling rclone's `sync/copy` directly with the same setting, without Mt. Sync, copied 573 MB in 0.9 seconds.
- **Possible fix:** rclone's `core/bwlimit` call sets a limit, but for the whole rclone process, so it would apply to every running job. A true per-job limit probably needs a separate rclone process. Neither has been tried.
- **Resolved:** a job with a limit now runs in its own rclone process started with `--bwlimit`, so other jobs and mounts are not slowed. The process ends with the job. Tested with 19.1 MB copies running together: a `4M` job averaged 4.2 MB/s and a job without a limit was not slowed. An invalid limit now fails the job with a message.

### 2. Default bandwidth limit is never used

- **Seen in source only:** `default_bandwidth` is saved and shown by the Settings tab, but nothing else reads it. The daemon only looks at the job's own limit.
- **Fix:** use it when a job has no limit of its own. Issue 1 must be fixed too, or it still won't work.
- **Resolved:** the default applies to each job with no limit of its own. Entering `off` in a job turns it off for that job. `--bwlimit` in the extra flags fields works too.

### 3. Finished jobs under-report files and bytes

- **Seen:** the totals in the job row and activity log were too low.

  | Job | Files to copy | Reported |
  |-----|---------------|----------|
  | Iceland 2026 | 19 | 17 |
  | Documents | 9 | 8 |
  | Videos | 2 | 1 |

  Very short jobs can report `0 B/s, ran for 0s`.
- **Cause:** the summary uses the figures from the last progress check instead of asking rclone for final ones. A comment at `src/daemon.cpp:979` describes this as a deliberate shortcut.
- **Fix:** request the final stats once when a job finishes, before writing the summary.
- **Resolved:** the daemon asks rclone for the final figures before writing the summary. Speed is now the average over the whole run, and runs under a second show `<1s`.

### 4. "Start Up & Shut Down" heading is missing in Settings

- **Seen:** that group has no heading, and GTK logs `Failed to set text 'Start Up & Shut Down' from markup`.
- **Cause:** the title is read as markup, so the plain `&` is invalid (`src/views/settings_view.cpp:229`).
- **Fix:** escape it as `&amp;`, or escape titles in the shared `preferences_group_set_title` helper. Check the French and German translations for the same problem.
- **Resolved:** the shared helper escapes group titles. Row titles and subtitles are now plain text, because job and remote names containing `&` had the same problem. The French and German translations have no `&` here.

### 5. Selected tab is hard to read in light mode

- **Seen:** the selected tab shows near-black text on dark blue.
- **Cause:** `src/window.cpp:41` sets a dark background for the selected tab but no text colour.
- **Fix:** add a light text colour to the same rule.
- **Resolved:** fixed in 0.9.41 with white text.

## Documentation

### 6. MARKETING.md doesn't match the app

- It says there are **four** compare filter buttons. There are five.
- It says all three notification settings default to **off**. "On Completion with Errors/Warnings" defaults to on (`src/settings.hpp`).
- It promotes bandwidth limits, which don't work (issues 1 and 2).
- **Resolved:** the filter buttons and notification defaults are corrected. The bandwidth claims are true from 0.9.42.

## This computer

### 7. Your `rclone rcd` process stopped

- **Seen:** the background rclone process on port 5571, using your real config, was running at the start of the session and gone by the end.
- **Cause:** unknown. The demo cleanup was written to stop only demo processes, but it hasn't been ruled out.
- **To do:** open Mt. Sync and check that any mounts and jobs you expect are running. Opening it should start the process again.
- **Resolved:** the process has been running again since 16:19 on 2026-12-25. Why it stopped is still unknown. Mounts and jobs were not checked.

## Not issues with Mt. Sync

These came from the demo setup and need no action:

- **Mount job failed:** the sandbox used for the demo doesn't allow FUSE mounts. Mounting was therefore not tested.
- **S3 copy never finished:** the demo S3 server failed to start because this rclone build rejected its `--addr` option.
