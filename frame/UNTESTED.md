# Built but not confirmed in the headset

One line per claim. When the owner has tested one, delete its line here and complete the text in README.md
and the release notes. Twenty-six headset sessions have confirmed most of the build, including (1.0.0)
Time Trial against the 3D ghost, Grand Prix at 60 frames a second at 90 Hz, the packed swapchain, the GX
thread, the narrow lock, the 33 ms interpolation window and the menu controllers in front of the screen.
What is left:

## Controls

- The held item drawn in your hand in first person (`cockpit_item_hand`, `cockpit_item_size`): mock only (the item
  test switch, log lines); its offset on the Frame's grip pose was tuned on Quest controllers.
- Throwing the held item with a swing (`cockpit_item_throw`): mock only, with injected throws; the thresholds
  (18 cm forward, 15 cm back within 120 ms) were tuned on Quest controllers.
- The game's rumble on the Frame controllers in gamepad mode (strength 0.7, the on/off duty mapping): mock log
  lines only.
- Gamepad mode with Steam's Steam Virtual Gamepad on SDL's slot 0 (every launch from Steam): the VR controllers'
  own SDL gamepad no longer a second GameCube controller on port 1, so player one is port 0 whatever button
  starts the game, and the menus' pointer, the menu button's Start and the panel's race pause reach it. Mock
  only (KARTFRAME_MOCK_STEAM_PAD=1); the log's "GameCube ports:" and "first rumble" lines show it in the headset.

## Settings menu

- Menu sounds (Audio tab, `audio.menu_sounds`): the tick, click, tab and Close tones in the headset panel, quiet and not
  doubled by the game; nothing in a race while the panel is closed; silent on Mute and at Master 0; the Steam click
  read from the Frame's Steam install. Unit tests and an SDL dummy-driver run only.

## Rendering and performance

- The game's window never shown in VR (lane nowin): no "desktop game" overlay in the headset, the settings panel
  visible 1.2 m ahead, Steam Input and the controllers as before with no window, and the window showing again
  after a failed VR start. Mock only (the window unmapped on Xvfb, the panel's quad in the layer list).
- The settings panel pausing a race (Start) and resuming it on close; never online. Mock log lines only.

- The item box (roulette) drawing in the right place during a race.
- Full-view 2D effects (Blooper ink, the black of a respawn) across the whole view. Deferred.
- Resident geometry (`KARTFRAME_RESIDENT_GEOMETRY=1`, off by default): mock only (-2 % GPU a set).
- Eye sizes above 1728 (`eye_resolution_scale`, `KARTFRAME_EYE_PX`, `KARTFRAME_RENDER_SCALE`): not measured in the mock or
  the headset; at 2160 the packed image is 4320 wide, over SteamVR's 4096 maximum view rect (frame/perf/LANE_AG.md).
- Heavy courses while focused (560+ draws a frame while driving): the one measured stretch (589 to 615 draws) was with
  the dashboard open and ran about 59 frames a second.
- Two and four player races (heavier; measured in the mock only: 2p 113 sets/s at 120 Hz, 6 % late).
- 120 Hz as an option (`KARTFRAME_REFRESH_HZ=120`): known to overrun the GPU at 1728 per eye.

- Eye-tracked foveated rendering through the shading rate attachment (the Frame's default path since lane/vrs): the GPU
  test passes on the Frame in sysmem and tiled (2x4 is clamped to 2x2 there), and mock dumps show full rate under the gaze,
  following it down and up; GPU time is not measured in a like-for-like race (the mock's demo race changes course every
  run). In the headset: "Shading rate attachment: enabled, 8x8", "passes with the rates" counting up; GPU time per level at
  0.80x and 1.00x eye resolution; no shimmer at the ring edges.
- The coarse-fragment mip compensation (lane/vrs-water): checked in the mock on the NVIDIA (water seam gone at forced
  4x4) and by `mkw_vrs_attachment_tests` there. On the Frame: that test's "with the compensation samples level 0"
  lines in sysmem; in the headset, Peach Beach at High: no seam or colour step on the water where the rings are,
  `KARTFRAME_VRS_LOD=0` to see the old one; no new shimmer in the outer ring; GPU time against before.
- Eye-tracked foveated rendering with density maps (`KARTFRAME_FOVEATION_PATH=fdm`, the Quest's path): mock and dry run
  only. In the headset: the log says "the system reports eye gaze supported", "Fragment density maps: enabled",
  and "gaze valid" near 100 %; the sharp area follows the eyes with no visible lag (watch the ready delay in the
  "Foveation: gaze in" line); no shimmer at the ring edges; HUD readable at each level; GPU time A/B Off, Low, Medium and
  High at `render_scale` 1.0 and 1.3, also with `KARTFRAME_FDM_LAYER=0` and with `KARTFRAME_FDM=0` (does Off cost anything
  against no density maps); `KARTFRAME_GAZE=0.6,0.6` puts the sharp area at the upper right (orientation); the first
  launch recompiles every pipeline once.

## Screen and menus

- The laser pointer's dot on the 2D menu screen (the ray shows, the dot on the screen does not yet).
- `hud_distance_meters` and `hud_width_meters` away from their defaults.
- `KARTFRAME_MENU_CONTROLLERS=projected` (screen in the room layer): only run in the mock, no image checked.

## Install and first run

- The Mario Kart Wii library art and the dock icon after a Steam restart, on a Frame that did not install them
  from this repository.
- The new art in Steam on the Frame: the portrait and wide with my logo put on at install by the kit's
  kartframe-mods (arm64), the logo over the hero, the icon. Desktop only so far (x86 helper, previews).
- Updating from 0.9.0-alpha.1 (new kit, so `setup.sh` runs again).
- setup.sh from the release tarball on a clean Frame, start to finish, by someone other than the owner.
- uninstall.sh on a real install.

## Settings menu (Material 3)

- In the headset: the whole menu (ray, trigger clicks, slider drags, stick left/right steps, drop-down menus,
  scrolling with the stick, tooltips under the ray), the welcome page and controls guide as Material 3 pages (the
  guide's controller models and callout lines), Advanced mapping and back, and how the wording reads.
- Tested on the desktop (x86-64, 2026-12-01): unit tests (`mkw_md3_menu_tests`: nudge, tooltips, single page;
  `mkw_vr_settings_panel_tests`: stick nudge timing); `frame/tools/menu-rows-test.sh` (70 rows each write their
  own key, read back and restore, in a mock run); the F10 window driven by XTEST on Xvfb in a mock run (a switch
  click, a slider drag, a tab change, wheel scroll then a click on a lower row, Advanced mapping open and Back,
  Close; Config.toml changed as expected); a crash page click in a mock run (MOCK_XR_AIM on Send report, answer
  file "send"); the welcome page in a mock run (KF_MOCKRUN_INTRO=1: Save and start clicked, welcome_complete written,
  page gone); KARTFRAME_LEGACY_MENU=1 shows the old ImGui panel and welcome (mock dumps) and F10 draws no Material 3
  window. Not seen on the desktop: the old F10 bar itself (headless runs never present) and the controls guide in
  the game (only as a render).
- Action set renamed `mkw_vr_controls_v2` (upstream 5a636a3f): on a Frame that ran 1.0.x/1.1.0, the left bumper
  (Nunchuk C) and the rest still answer, and the log's bindings-accepted line appears once.
- Share buttons (Controls tab, `[vr] share_buttons`, off by default; lane/share-buttons, issue #2): with it on, Edit
  controls adds the pressed button and a second press takes it off. Desktop tests only. In the headset: the row, then
  Wii Remote + Nunchuk, D-pad down given slot B (the Frame's A) while Wii B keeps it, A brakes and presses down in a
  race; a chip with three or more buttons still fits its 172 dp; off again, a press swaps the same as previous
  versions.
- Edit controls on the game's controller (2026-12-01, lane/edit-controls; replaces the action list and the Steam Frame
  diagram). In the headset, not yet:
  - Gamepad and Wii Remote + Nunchuk pages on the panel: the GameCube and Wii Remote + Nunchuk drawings, the chips,
    a line to the chip under the ray, chip tooltips;
  - choosing a chip with the trigger, then answering with each kind of source: A, B, X, Y, Menu, a bumper, a trigger,
    the D-pad; a swap (e.g. GameCube X given the right bumper: Z gets Y); the countdown and the 6 s give-up;
  - Cancel with the trigger on it, and A on it; the trigger anywhere else binds the trigger; the button that answered
    does not also click what is under the ray;
  - in a race, Gamepad, the defaults (Baiji VR's): the Frame's B accelerates, A brakes and, held, reverses, the left
    trigger uses items, the right trigger drifts (analog L and R follow the triggers), Y looks back; with the right
    trigger and B held the kart drifts and does not reverse; a trigger given to GameCube B reverses with the accelerator
    held; GameCube Y and Z when given a button;
  - in a race, Wii Remote + Nunchuk: B accelerates, A or the right trigger drifts, the left bumper looks back, the left
    trigger uses items, Menu pauses (Plus); the right bumper tricks (a button shake: Dolphin's 6 Hz, 10 cm, cut to 3.4 g,
    only seen as numbers on the desktop) and shaking the controller still does; a View tap presses Minus and a hold
    still opens the settings;
  - Face buttons By label: A accelerates (GameCube A, Wii A), B brakes (GameCube B) or drifts (Wii B), X is GameCube X
    and Wii 1, Y GameCube Y and Wii 2; the chips and the guide name those buttons; Edit controls under By label takes the
    button pressed; flipping back gives the old buttons; the settings panel and the game menus' pointer do not swap;
  - the game's menus: the triggers still point and select (the pointer reads the triggers themselves, not what Edit
    controls gives them) and never confirm or go back, though a pull now also sends GameCube L or R there; the Frame's B
    confirms and A goes back (By position); the left trigger no longer brakes or reverses (hold A with B let go);
  - an old Config.toml from the headset: never changed, it becomes the new defaults; changed, the same buttons as
    before;
  - the controls guide page with the game controller and callouts; the swap rows hidden with Frame controllers and
    shown with other VR controllers.
  Tested on the desktop: `mkw_frame_controls_tests` (changed old tables press what the old layout pressed, by position,
  for every source alone, with either trigger held and with the grips; old defaults become the new ones; each Frame
  button's game button in both Face buttons settings and both modes; the game menus' pointer selects with either
  trigger and not with B; analog L and R and the pad filter; the shake
  wave; Baiji VR's swap, cancel, countdown and Wii Remote cases for the state machine, by label and by position; a
  source never presses two controls after 500 random swaps); `mkw_vr_config_tests` (old and new Config.toml sections,
  face_buttons, the tables read the same with either setting); `mkw_md3_menu_tests` (chip clicks, a disabled place, the
  drawings stay in their area); `menu-rows-test.sh` (69 rows, Face buttons among them); the F10 window in a mock run
  (XTEST clicks on Controls, Edit controls and the GameCube X chip, then MOCK_XR_PRESS of the right bumper: the log has
  `Gamepad X <- Right bumper` and `Gamepad Z <- Y`, Config.toml `gc_x = ["right_bumper"]`, `gc_z = ["x"]` (slot X, the
  Frame's Y by position)).
  Not driven on the desktop: Cancel under the pointer (trigger or A), the countdown on screen, Reset to defaults.

## Crash reports

- On the Frame (arm64): the host stack in a real crash file, the build id link flag through a new kit, the crash
  question panel in VR, and Send report to the real Sentry project from the wrapper. On the desktop (x86-64):
  `mkw_host_stack_tests` (a real SIGSEGV and SIGABRT, the record's stack and build id), `mkw_crash_prompt_tests`
  (the question and its answer file) and `frame/test-wrapper-crash-report.sh` (crash, question, Send report and
  Don't send through kartframe.sh, to a Sentry stand-in on 127.0.0.1) pass, and a desktop mock run shows the question.
- Sentry naming the functions from `frame/upload-symbols.sh` for a player's build (same build id as the owner's?).
- Report a problem in the headset: the row, the page with the percentage, See what's sent scrolling through the
  whole log, and Send report to the real Sentry project from the wrapper on the Frame. On the desktop
  `mkw_problem_report_tests` and `frame/test-wrapper-problem-report.sh` pass (fake DSN on 127.0.0.1).
- How long making the report takes on the Frame (`std::regex` over 2,000 lines). The desktop masks 2,250 log lines in
  0.17 s.

## Mods page

- The Mods page's helper is C++ now (`kit/bin/kartframe-mods`, `runtime/tools/mods`) and nothing of it has run on
  the Frame yet. On the desktop: `mkw_mods_tool_tests` and `mkw_mods_page_tests`, an install from a local server
  through the real Mods tab in a mock run (stand-in `setup.sh`), the arm64 build under qemu fetching the live
  catalogue with the Frame's own libcurl, and a sparse 4.4 GB zip64 file. Not run yet: a real Google Drive download
  (the confirm page), Retro Rewind's feed and updates, a real `setup.sh --profile` build, a disc image through nodtool,
  and the helper under Steam (the Steam runtime's library paths are dropped for it; is libcurl the Frame's?).
- Mods surviving an app update, desktop only (`frame/test-relink.sh`, `frame/test-installer.sh`): how long a
  relink of the base game and of a pack takes on the Frame.
- install.sh from 1.1.0 to the next release recording the old build trees (`setup.sh record` with 1.1.0's kit and
  toolchain), so that first update is a relink. An install run from inside the app folder can't record them, so
  its first update is a full build.
- The wrapper's relink before the start: the view stays blank in VR while it runs.
- `kartframe-mods rebuild` started by the wrapper, at idle priority beside the game.
- "Needs a rebuild" and "Rebuild for this version" on the Mods page in the headset.
- A build waiting in bin.next while its game runs, then taking over at the next start.
- FrameDrop's run.sh reaching install.sh's refresh after an update.
- A real pack's translation (translate-mod, emit-build-shards) writing the same files twice, so a VR update keeps
  its compiled code; only the base translation was checked, and no pack was on the desktop.
- How long install.sh's refresh takes with the packs on the Frame (FrameDrop's run.sh waits for it before the start).

## Built-in updater

Desktop only so far: `mkw_app_update_tests`, `mkw_mods_page_tests` and `frame/test-app-update.sh` (a local stand-in
for GitHub, toy releases, the update while a toy pack runs, the restart through the wrapper). Not run:
- Against the real GitHub: the API answer for a real KartFrame release, its `digest` field, the redirect to
  release-assets.githubusercontent.com, and the first release that has the updater offering the one after it.
- On the Frame: the System tab's Updates rows in the headset (only built, never seen), the download and unpack of
  a real release beside a race, and how long the whole update takes.
- The systemd user scope: whether Steam ending the game (quitting from the Steam menu while it installs) leaves
  the job alone in its scope. If it does not, the next start puts the snapshot back.
- The 3x estimate of the unpacked size before the download, on a real release tarball.
- An install on a full disk part-way through (only the check before the download was tested).
- Restart now from the menu in the headset: tested only as the toy game's exit 75 through the wrapper.
- A FrameDrop install updating itself, and FrameDrop with an older zip on the Frame (desktop: run.sh dry run).
- Frametanium Plus seeing the new VERSION after a built-in update, and what its own rollback does then.
