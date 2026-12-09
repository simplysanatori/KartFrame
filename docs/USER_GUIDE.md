# KartFrame user guide

The full reference for playing KartFrame on the Steam Frame: install details, every control, every setting, performance, files and troubleshooting. The short version is in the [README](../README.md).

## Status

Version 1.0.0, the first release. It plays on my Steam Frame at 1728 pixels per eye and 90 Hz, with both eyes rendered on every refresh from your head position at that refresh, and the game at its full 60 frames a second in Time Trial and Grand Prix. Menus sit on a steady flat screen with the controllers and the pointer in front of it, and the race HUD is on a virtual screen.

**Compared with the Lepton APK.** Before KartFrame I played the upstream Quest APK through Lepton. There the game showed its 60 frames at 72 Hz with judder, or blurred at 120 Hz, because the Android build leaves the game's frame interpolation out. The image ghosted and doubled when I turned my head, menus ran at 37 to 45 frames a second, and anything above 1728 per eye brought stalls of 30 to 50 ms. Every launch needed adb workarounds, a re-signed APK and a patched dex, and the controls were whatever SteamVR's remap of the Vive-wand bindings allowed. Here the game's own interpolation runs at 90 Hz, the picture is clean when you turn your head, menus run at the display rate, the controls are made for the Frame controllers, and one Steam shortcut starts it. The chip does less work for the same game, with native code and no Android system underneath, so battery life should be better too.

Known issues:

- 120 Hz is there if you want to try it, but at 1728 per eye the GPU runs out of time and SteamVR skips frames.
- The heaviest parts of a few courses dip a little below 60.
- Anything else heavy running on the Frame while you play (a compile, a download) makes it stutter.

## Install details

The steps are in the [README](../README.md#install). What each step does:

**`frame/install.sh`.** The installer unpacks the program into `~/Games/KartFrame/app`. It adds **KartFrame Wii** to your Steam library as a non-Steam shortcut, or updates the entry if it is there. An entry still called KartFrame from 1.1.0 or older is renamed, not added again. It converts the Frame's controller models from SteamVR's own files. The script talks to Steam through its local debugging port, which SteamOS has on by default.

The installer also gives the entry its library art: Mario Kart Wii key art from SteamGridDB for the portrait, wide and hero images (downloaded at install from fixed links, never shipped; ffmpeg is needed for the hero; credits in `frame/art/CREDITS.md`), the KartFrame logo and the dock icon. On the portrait and wide, the KartFrame logo goes where the game's title was. Without a network or ffmpeg, a slot gets the backdrop that ships in `frame/art`. Art it replaces is saved under `~/.local/share/icon-backups`. `--no-art` skips all of it, and `--art DIR` installs your own images (`p.png`, `wide.png`, `hero.png`, `logo.png`, `icon.png`). If Steam does not take the dock icon while it runs, stop Steam and run `python3 frame/art/art.py --vdf ~/.local/share/Steam/userdata/<id>/config/shortcuts.vdf --appid <appid>`.

**`setup.sh`.** Setup checks that the disc is RMCP01, extracts it to `~/.local/share/KartFrame/game`, translates the game, compiles it with the bundled compiler and installs the finished program. It took about 6 minutes on my Frame. It can be run again after an interruption and picks up where it stopped.

**Updating.** KartFrame asks GitHub for a newer version once a day, when it starts. **System > Check for updates** turns that off. When there is one, **System > Updates** says **Update available: KartFrame <version>** with its size. **Update** downloads it, checks it against its SHA-256 and installs it while you keep playing, with a percentage under it. Then **Restart now** starts the new version. The Steam library entry and its art stay as they are. Pre-releases are never offered, and an older version never replaces a newer one. Before the download it checks that there is room for the tarball and what it unpacks to. If the install fails, the program folder goes back to the version you had. If it is cut off (the Frame turns off), the next start puts it back.

It works the same for a FrameDrop install: it updates the same `~/Games/KartFrame/app`. FrameDrop's `run.sh` installs its zip again only when the zip itself changes, and the installer in newer zips never puts an older version over a newer one. Frametanium Plus reads the installed version from that folder's `VERSION`, so it sees the update too.

Or update by hand: run `frame/install.sh` with the new tarball. It brings the base game and your installed packs over to the new version by itself. Most updates only change the VR side. Then the compiled game is kept: the translation may run again (it comes out the same), and only the link and a few files compile. When an update changes what the translated game is compiled against, the base game is compiled again (about 5 minutes), and a pack is rebuilt in the background the next time you start into it. If the game is running during the update, the new build waits and takes over at the next start.

**Uninstalling.** The installer changes nothing outside the folders listed under [Files](#files), the Steam shortcut and the controller models. To remove KartFrame, run `~/Games/KartFrame/app/tools/uninstall.sh`. It keeps your data folder unless you pass `--purge`.

### Install with FrameDrop

[FrameDrop](https://framedropvr.com) can install this too: [Install with FrameDrop](https://framedropvr.com/install?manifest=https%3A%2F%2Fgithub.com%2Fsimplysanatori%2FKartFrame%2Freleases%2Flatest%2Fdownload%2Fkartframe.framedrop.json). The release has a `kartframe-<version>-framedrop-linux-arm64.zip` and a `kartframe.framedrop.json` for it. FrameDrop unpacks the zip on the Frame and adds its own library entry, which runs the `run.sh` in the zip. The first time it runs, and again after an update, `run.sh` runs `install.sh` with the Steam shortcut step turned off, so you get FrameDrop's entry and no second one from the installer, and then starts KartFrame through its launch wrapper. The one time disc setup is still yours to run, with `~/Games/KartFrame/app/setup.sh`.

## First run

The launch wrapper checks that the installed program was built for the installed kit. If it was not (an update that did not finish), it builds it for the kit before the game starts and logs that to `setup.log` in the session folder. It only stops when that build fails, with the reason in `launch.log`; then run `setup.sh` again.

On the very first start the game creates its own settings file and a fresh Wii save area. The game makes the Wii licence in-game on first boot.

If the game cannot find the disc files, the setup did not finish. Run `setup.sh status` to see which step is missing.

## Controls

The game sees a Wii wheel and pad. The Frame controllers are mapped like Baiji VR's Steam Frame profiles. In Gamepad mode the game sees a GameCube controller:

| Steam Frame | GameCube | In the game |
|---|---|---|
| **B** | A | Accelerate, and confirm in menus |
| **A** | B | Brake; held, reverse; back in menus |
| **Y** | X | Look back |
| **X** | Y | |
| Left trigger | L | Use item |
| Right trigger | R | Drift |
| Right bumper | Z | |
| Right **Menu** | Start | Pause |
| Left D-pad | D-pad | Menu navigation; directional tricks |
| Left stick | Control stick | Steer, and move in menus |
| Right stick | D-pad | Directional tricks |
| Both grips | R | Drift |
| Right stick click | | Switch between the first-person cockpit and the game's own camera |
| Left **View** | B | Back. Held for half a second, it opens the VR settings panel. Pressed while the panel is open, it closes it |

In Wii Remote + Nunchuk mode:

| Steam Frame | Wii Remote + Nunchuk |
|---|---|
| **B** | A (accelerate) |
| **A**, right trigger | B (drift) |
| **Y** | 1 |
| **X** | 2 |
| Right bumper, or shaking the right controller | Shake (trick) |
| Left bumper | Nunchuk C (look back) |
| Left trigger | Nunchuk Z (use item) |
| Right **Menu** | Plus (pause) |
| Left D-pad | D-pad |
| Left stick | Nunchuk stick (steer) |
| Right stick up, down | 1, 2 |
| Right controller | Pointer |
| Left **View** | Minus. Held for half a second, it opens the VR settings panel |

**Face buttons** (Controls tab): By position, the default, uses the Frame's **A**, **B**, **X** and **Y** by where they sit, as in the tables. By label uses the letter printed on them: **A** is GameCube A, **B** is B, **X** is X and **Y** is Y; on the Wii Remote **A** is A, **B** is B, **X** is 1 and **Y** is 2 (the right trigger stays B). It changes the game's buttons only, not the menus' own pointing.

To change the buttons, open the settings, then Controls, then Edit controls. The page shows the game's controller: the GameCube controller in Gamepad mode, the Wii Remote and Nunchuk in Wii Remote + Nunchuk mode. Select one of its buttons, then press the Steam Frame button that should press it. If another of the game's buttons had that Steam Frame button, the two swap. With **Share buttons** on (Controls tab), the Steam Frame button is added to the game's button instead and the others keep theirs, so one Steam Frame button can press several: press it again on the same game button to take it off (not the game button's last one). Reset to defaults brings the tables above back.

In the game's menus, point with a controller and pull the trigger to select. In the settings panel, the trigger or **A** selects and **B** goes back.

Hand steering (`hand_steering`, on by default): in the first-person cockpit, squeeze a grip near the wheel to hold it and steer by turning your hands, with one hand or both. The right trigger drifts there. Release both grips and the left stick steers again. Elsewhere the grips drift.

Also:

- **Held item.** In first person the item you hold is drawn in your hand (`cockpit_item_hand`: `"right"` by default, `"left"` or `"off"`; `cockpit_item_size`, 0.2 m).
- **Swing to throw.** With an item, a quick swing of that hand forward or back throws it that way. The hand must be off the wheel (`cockpit_item_throw`, on by default). A swing counts at 18 cm forward or 15 cm back within 120 ms; `KARTFRAME_THROW_*` changes that, and tell me if it feels too stiff or too loose.
- **Rumble.** The game's bumps and hits shake both controllers (`KARTFRAME_RUMBLE`, strength 0.7 by default, `0` turns it off).
- **Menu controllers.** The controllers and the pointer ray sit in front of the menu screen (`KARTFRAME_MENU_CONTROLLERS=eyes`).

## Settings

Hold left View for half a second. The VR settings panel opens: tabs on the left, settings on the right. Point and pull the trigger to change a setting, hold the trigger on a slider to drag it, push the stick left or right to move the slider under the ray one step, and up or down to scroll. Point at a setting for a short note on it; a greyed-out setting's note says why. In a race, opening it pauses the game and closing it continues (a race you paused yourself stays paused); online it never pauses. On the desktop, F10 opens the same menu. Everything on it is also in `~/.local/share/KartFrame/UserData/Config.toml`, which is seeded from `Config.frame.toml` on the first run. The keys that matter:

| Key | Default | What it does |
|---|---|---|
| `[vr] eye_resolution_scale` | 0.8 | Pixels per eye as a fraction of the panels' own 2160, so 1.0 is 2160 and 0.8 is 1728 (what SteamVR's Auto picks on the Frame). 0.9 is 1944, 0.95 is 2052. The wrapper asks SteamVR for exactly that size and the game renders the same. The panel's "Resolution per eye" slider (0.50 to 1.50, shown as e.g. "0.80x · 1728") writes it; it applies at the next launch. Above 0.8 costs GPU time, see [Performance](#performance). An older config with `render_scale` (a fraction of 1728) and no `eye_resolution_scale` counts as `render_scale` x 0.8, the same pixels; the slider writes the new key and the old one is then ignored |
| `[vr] frame_interpolation_fps` | 1 | 1 renders at the headset's refresh rate, interpolated from the game's 60 frames a second |
| `[vr] frame_pacing` | `"auto"` | `auto`, `inline` or `pipelined`. Auto picks pipelined |
| `[vr] refresh_rate` | 90 | 90 or 120. The launch wrapper sets it as SteamVR's rate for this game at every launch, and the game follows. 90 is the default: at 1728 per eye the GPU overruns 120 Hz and SteamVR skips frames in bursts. At 90 Hz each of the game's 60 frames a second spans 1.5 refreshes instead of 2 (interpolated). |
| `[vr] menu_shader_quality` | 0 | 0 is a plain dark background behind the menus |
| `[vr] hand_steering` | true | Grips hold the wheel in the first-person cockpit |
| `[vr] cockpit_item_hand` | `"right"` | The hand that holds your item in the first-person cockpit (`"left"`, `"right"` or `"off"`), and the hand whose swing throws it |
| `[vr] cockpit_item_size` | 0.2 | The held item's size in metres |
| `[vr] cockpit_item_throw` | true | A quick swing of the item hand forward or back throws the item that way |
| `[vr] first_person_toggle_click` | true | The right stick click switches the first-person cockpit on and off |
| `[vr] hud_virtual_screen` | true | Menus and the race HUD on a virtual screen |
| `[vr] hud_distance_meters` | 2.0 | How far away that screen is |
| `[vr] hud_width_meters` | 2.4 | How wide it is |
| `[vr] foveated_rendering` | `"low"` | Eye-tracked foveated rendering: `off`, `low`, `medium` or `high`. Lowers the resolution outside where you look, to save GPU time. Live. Picking a level sets the four ring keys below; without them the level's own rings are used. An older `[vr] foveation` key is read as the same level when this one is absent |
| `[vr] foveation_inner_radius`, `foveation_middle_radius` | level's | The rings around where you look, in percent of half the eye's picture (10 to 80, 20 to 100): full resolution inside the inner one |
| `[vr] foveation_middle_rate`, `foveation_outer_rate` | level's | Resolution between the rings and beyond: 0 full, 1 half (1x2), 2 quarter (2x2), 3 eighth (2x4; on the Frame, whose GPU has no 2x4, it shades as a quarter and the menu has no eighth), 4 sixteenth (4x4) |
| `[audio] menu_sounds` | true | The settings menu's own sounds, the ones Azahar VR and Boto VR make: a soft tick when the ray comes onto a control, a click on a press, a tone for a tab and one for Close. Only while the menu is open; they follow Master and Mute and are not the game's UI volume. The Audio tab's "Menu sounds" switch writes it. The click is Steam's own, read from your Steam install if it is there |
| `[video] resolution_multiplier` | 1.0 | Game resolution on the Display tab: the game's own render size (640x528 at 1). It sets how sharp the menus and Window and Flat races look; Immersive races barely use it |

I do not ship a default below 1728 per eye. Lower values of `eye_resolution_scale` work, but the picture gets soft.

### Test switches

Switches for testing go in `~/.local/share/KartFrame/session.env`, one `NAME=value` per line, read at the next launch only:

| Name | What it does |
|---|---|
| `KARTFRAME_PACING` | `auto`, `inline` or `pipelined`, overriding the config |
| `KARTFRAME_DESKTOP_WINDOW` | `hidden` (default): the game's flat window is never shown in VR, so SteamVR shows no "desktop game" screen over the game. `clear` maps it see-through instead, `shown` brings back the old window, to compare |
| `KARTFRAME_REFRESH_HZ` | 90 or 120 for this launch, instead of `[vr] refresh_rate` (default 90) |
| `KARTFRAME_GX_THREAD` | `1` (default) runs the game's graphics work on its own thread: game-thread CPU 13.2 to 8.5 ms a frame, 8 to 11 frames a second more in Grand Prix. `0` or `off` goes back to one thread, to compare |
| `KARTFRAME_INTERP_MAX_MS` | Milliseconds of gap across which the interpolation keeps the previous frame (default 33, so one missed retrace glides instead of stepping; sets drawn without a previous frame went from 4.9 % to 0). `0` or `off` goes back to the game's own 1.5 intervals |
| `KARTFRAME_WORKER_LOCK` | `narrow` (default) or `full`: how long the frame worker holds the renderer lock per refresh set. `narrow` holds it for the set's setup only and encodes the eyes outside it, so the graphics thread blocks less: its lock wait fell from 5.0 to 1.7-2.6 ms a frame and Grand Prix went from 53.9 to 60.0 frames a second, with no fault or late set. `full` holds it for the whole set, as before, to compare |
| `KARTFRAME_EYE_PX` | Exact pixels per eye for this launch, 1024 to 4096; asked of SteamVR and given to the game. Wins over everything else |
| `KARTFRAME_RENDER_SCALE` | `eye_resolution_scale` for this launch, e.g. 1.0 for 2160 per eye (pixels = 2160 x it). Used when `KARTFRAME_EYE_PX` is not set |
| `KARTFRAME_SYSMEM` | 1 turns on the GPU's direct memory rendering mode (`TU_DEBUG=sysmem`), 0 turns it off; by default it is on, except with `KARTFRAME_FOVEATION_PATH=fdm` and foveated rendering on (density maps need tiled rendering) |
| `KARTFRAME_FDM_LAYER` | 0 disables Valve's foveation layer in the Vulkan chain, to compare |
| `KARTFRAME_FDM` | `0` keeps the game's own fragment density maps (eye-tracked foveation) off for this launch, and their flag on every pipeline with them; `1` asks for them even without eye tracking |
| `KARTFRAME_FOVEATION_PATH` | `vrs` foveates only with a shading rate attachment (a rate per 8 x 8 pixels on the Frame), `fdm` only with fragment density maps; unset, the attachment where the GPU has it, else density maps |
| `KARTFRAME_FDM_OFFSET` | `1` moves one density map per eye under your gaze instead of making a map for each place you look (only on a GPU with `VK_EXT_fragment_density_map_offset`). Off by default for now: on the Frame the spot you look at then always gets the middle ring's resolution |
| `KARTFRAME_EYE_GAZE` | `0` does not ask SteamVR for eye gaze: no eye-tracked foveation, and no density maps |
| `KARTFRAME_GAZE` | `x,y` forces where you look for foveation tests, as tangents of the head's view (`0,0` straight ahead, `0.5,0.4` up and right) |
| `KARTFRAME_END_PHASE` | `after` (default), `before`, or `off`: when in the refresh each frame is handed to SteamVR, against the compositor grid the wrapper's helper publishes. `off` hands over at the wake-up |
| `KARTFRAME_STEREO_PACKED` | `1` (default) puts both eyes of a set in one 3456x1728 swapchain image, released once. `0` or `off` goes back to one swapchain per eye. That layout is retired: it brings the right-eye double image back, and `KARTFRAME_MENU_CONTROLLERS=eyes` needs the packed one |
| `KARTFRAME_END_DELAY_US` | A fixed delay after the wake-up instead of the grid, in microseconds; also the fallback when the grid is missing (4000) |
| `KARTFRAME_MENU_CONTROLLERS` | `eyes` (default) draws the controllers and the ray in front of the menu screen in 3D, one screen quad per eye (needs the packed default, else off is used). `off` goes back to the old look, where they sit behind the screen; `projected` draws the screen into the room layer instead (softer text) |
| `KARTFRAME_RUMBLE` | `0` turns off the game's rumble on the controllers; a strength such as `0.4` or `1.0` sets it (default 0.7; `1` alone means on at the default) |
| `KARTFRAME_THROW` | `0` turns off the swing to throw for this launch (`[vr] cockpit_item_throw`); `KARTFRAME_THROW_FORWARD_CM`, `_BACK_CM` and `_WINDOW_MS` change its thresholds (defaults 18, 15, 120) |
| `KARTFRAME_GHOST_MONO` | `1` brings back the game's flat Time Trial ghost; `KARTFRAME_GHOST_ALPHA` (default 0.5) sets how strong the 3D ghost is |
| `KARTFRAME_RESIDENT_GEOMETRY` | `1` caches display lists on the GPU (off by default; about 2 % less GPU time) |
| `KARTFRAME_CPULOG` | `1` logs one `cpulog:` line a second (game CPU, run-queue wait, lock waits, core clocks); `thermal.tsv` is always written |
| `KARTFRAME_VRTIMING_FRAMES` | 1 logs every compositor frame to `vrframes.log` in the session folder |
| `KARTFRAME_SENTRY_TEST_CRASH` | `1` makes the game crash 5 seconds after it starts, to try [crash reports](#crash-reports). Add `KARTFRAME_SESSION_ENV_ONCE=1` so only one launch crashes |
| `KARTFRAME_HOME` | The data folder, if it is not `~/.local/share/KartFrame` |

## Mods

Hold left View, then open **Mods**. Each pack is built on the Frame from your own disc, like the base game.

- [Retro Rewind](https://mkwiiki.org/wiki/Retro_Rewind): hundreds of retro tracks from earlier Mario Kart games. **Install** downloads and builds it.
- [Mario Kart Wii Deluxe](https://gbatemp.net/threads/mario-kart-wii-deluxe-x-mod-has-been-updated-to-v10-bringing-over-700-tracks.679601/): over 700 tracks, new characters and music. Pick an edition (Purple, Purple Lite, Blue, Red or Green). It has no direct download: **Get from the Deluxe Discord** opens its page. Save the pack's zip or disc image in Downloads, then **Add from file**.

**Play** restarts the game into the pack. To go back, pick **Mario Kart Wii** under **Game**, then **Restart now**. **Update** gets a pack's new version, and **Remove** deletes it.

After an app update that needs a pack compiled again, its row says **Needs a rebuild**. **Rebuild for this version** builds it from the files already there, with no download. Starting into that pack starts the same rebuild by itself and runs the base game until it is done.

A build takes a while. While you play it only uses spare CPU, so it takes longer. Each pack needs about 3 GB (Retro Rewind) to 7 GB (Mario Kart Wii Deluxe) free.

## Performance

Measured on my Frame from the session logs (Grand Prix at the defaults, driving seconds):

| | |
|---|---|
| Display | 90 Hz (120 Hz optional), 1728 x 1728 per eye |
| Game | 60.0 frames a second, 5 s minimum 59.5 to 59.9 |
| Eyes | 90.7 sets a second, 0 late, 0 repeated |
| GPU per set | about 8.7 to 8.9 ms of the 11.1 ms a refresh at 90 Hz (99th percentile 9.8 to 9.9) |
| Heaviest stretch measured | 589 to 615 draws a frame, with SteamVR's dashboard in front and the game running behind it: about 59 frames a second (5 s minimum 58.1) |
| First run | about 6 minutes from the disc: extract 1 minute, translate 50 seconds, compile 5 minutes |

How the build paces frames is in [AGENTS.md](../AGENTS.md#performance-internals). For reading your own numbers:

- Every second, the game logs one `vr pacing:` line with the refresh rate, the sets rendered, interpolated, late and missed, and GPU and encode times. `report.txt` in each session folder sums them up, and `tools/session-report.py` lays several sessions side by side. `thermal.tsv` has temperatures, clocks and how busy the game's CPUs were.
- Keep builds and other heavy work off the Frame while you play. `launch.log` warns if compilers are running at launch, and `report.txt` has a `machine` line with the other processes' CPU use.

## Files

| What | Where |
|---|---|
| Program, wrapper, kit, toolchain, translator | `~/Games/KartFrame/app` |
| Game files, built game, saves, settings | `~/.local/share/KartFrame` (`game/`, `build/`, `bin/`, `UserData/`) |
| Mod packs | `~/.local/share/KartFrame/mods/<pack>/` |
| Controller models | `~/.local/share/KartFrame/UserData/controller_models/frame` |
| Session logs | `~/.local/share/KartFrame/sessions/<date-time>/` (`launch.log`, `stdout.log`, `game.log`, `vrtiming.log`, `report.txt`); `sessions/latest` points at the newest |
| Downloaded tools | `~/.cache/kartframe` (nodtool, fetched by `setup.sh`) |
| One launch's test settings | `~/.local/share/KartFrame/session.env` |
| A crash report waiting for your answer | `~/.local/share/KartFrame/crash-report/` |

The game does not write to `~/.local/share/WiiCompiled`.

## Troubleshooting

- **`install.sh` says Steam's debugging port is not reachable.** Start Steam and run it again.
- **The game does not start and `launch.log` says it refuses.** Read the reason in `~/.local/share/KartFrame/sessions/latest/launch.log`. If it names a kit mismatch, the build before the start failed: `setup.log` in the same folder says why. Run `setup.sh` again.
- **`setup.sh` says the disc is not Mario Kart Wii RMCP01.** Only the clean PAL disc is supported.
- **SteamVR's per-app settings were not applied.** `launch.log` lists each one and what SteamVR holds after the write. They are only set when the game is started from the Steam library.
- **Motion is uneven.** `report.txt` shows late and repeated sets per second and, on its `machine` line, how much CPU other processes used. A few percent late is normal; more usually means something else is using the GPU or the CPUs (a recording, a stream, a compiler), or KartFrame's settings panel is open (the SteamVR dashboard itself costs nothing).
- **The world doubles when you turn your head.** Check `launch.log` for `KARTFRAME_STEREO_PACKED=1`; `0` brings the old double image back.

## Reporting a problem

In the menu: **System** > **Troubleshooting** > **Report a problem**. It makes a report of this session and shows it before anything happens:

- **See what's sent** shows the whole report, exactly as it would be sent.
- **Send report** sends it to me through [Sentry](https://sentry.io), the same way as a crash report. It only sends when you choose it, and only that one report.
- **Cancel** deletes it. Nothing is sent.

The report holds this session's game log (the last 2,000 lines), the launch log, `Config.toml`, KartFrame's version, SteamOS's version and your graphics chip and driver. It's masked the same way as `collect-logs.sh` below. If sending fails, the report is kept: **Send report** tries again, now or the next time you open **Report a problem**. A build without a crash reporting address has no **Send report**; use `collect-logs.sh`.

There's no text box in the headset, so open an issue as well if you can: say what happened and quote the report ID KartFrame shows after sending.

Or open an [issue](https://github.com/simplysanatori/KartFrame/issues) with what you did, what you expected and what happened, and the output of:

```sh
~/Games/KartFrame/app/tools/collect-logs.sh
```

It gathers the newest session's logs into one archive, `kartframe-logs-<date-time>.tar.gz` in your home folder, and masks IP and MAC addresses, host names, network names, serial numbers, Steam ids, email addresses and user names in paths. The masking is a best effort. Read the files before you attach them.

## Crash reports

If KartFrame crashes, it asks you about it the next time you start it in VR, before anything else:

- **Don't send** deletes the report. Nothing is sent.
- **See what's sent** shows the whole report, exactly as it would be sent.
- **Send report** sends it to me through [Sentry](https://sentry.io), a crash reporting service, so I'm notified and can work on it. It only sends when you choose it, and only that one report.

A report holds what happened (the crash, or the fatal error the game reported), KartFrame's version, SteamOS's version, your graphics chip and driver, the refresh rate, eye size and race camera, the stack (memory addresses and the names of the program's files, with their build IDs), the game's crash file, the last 2,000 lines of the game's log and the launch log. Your home folder is shown as `~`, your user name as `<user>` and your computer's name as `<host>`; IP and MAC addresses, email addresses and Steam ids are removed. The report holds no account. Everything KartFrame connects to is in [Privacy](PRIVACY_AUDIT.md).

KartFrame sends nothing in the background. If sending fails (no network, for example), the report is kept and you're asked again at the next start. A build without a crash reporting address has no Send report; the question then points you to `collect-logs.sh` above.
