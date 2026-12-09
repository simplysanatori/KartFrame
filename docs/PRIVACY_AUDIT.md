# Privacy

Everything KartFrame connects to, and when. It has no account, no analytics and no tracking. The game itself makes no network connection; the launcher and the mods helper do the few below.

## What connects, and when

| When | Where | What for |
|---|---|---|
| Install | SteamGridDB (`cdn2.steamgriddb.com`, and its API only if you have a key in `~/.config/steamgriddb/api_key`) | The Steam library art |
| First run, once | GitHub (encounter/nod releases) | nodtool, which extracts your disc. Checked against its sha256 |
| Each start, in the background | `raw.githubusercontent.com` (gc-wii-game-fixes) | The Mods page's list. One fetch per run |
| When you install or update Retro Rewind | `update.rwfc.net` | Retro Rewind's own files and versions |
| When you install a Deluxe X edition | Google Drive | That edition's files |
| When you choose Send report | Sentry | That one crash report or problem report |
| At start, at most once a day, unless Check for updates is off | GitHub (`api.github.com`, KartFrame's latest release) | Whether there's a newer KartFrame |
| When you choose Update | GitHub (KartFrame's release downloads) | The new release and its checksum |

The mods helper, which also does the updates, only connects to GitHub, Google Drive and Retro Rewind's server. Any other address is refused.

## Crash reports and problem reports

Nothing is sent unless you choose Send report, and only that one report. What a report holds is in the [user guide](USER_GUIDE.md#crash-reports).

Sentry sees the address a report comes from, like any website does. The report asks it not to keep it (`infer_ip` never, an empty place), and I've set the project not to store IP addresses. A report has no user and no server name.
