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

## Rendering and performance

- The item box (roulette) drawing in the right place during a race.
- Full-view 2D effects (Blooper ink, the black of a respawn) across the whole view. Deferred.
- Resident geometry (`KARTFRAME_RESIDENT_GEOMETRY=1`, off by default): mock only (-2 % GPU a set).
- Eye sizes above 1728 (`render_scale`, `KARTFRAME_EYE_PX`, `KARTFRAME_RENDER_SCALE`): not measured in the mock or
  the headset; at 2160 the packed image is 4320 wide, over SteamVR's 4096 maximum view rect (frame/perf/LANE_AG.md).
- Heavy courses while focused (560+ draws a frame while driving): the one measured stretch (589 to 615 draws) was with
  the dashboard open and ran about 59 frames a second.
- Two and four player races (heavier; measured in the mock only: 2p 113 sets/s at 120 Hz, 6 % late).
- 120 Hz as an option (`KARTFRAME_REFRESH_HZ=120`): known to overrun the GPU at 1728 per eye.

## Screen and menus

- The laser pointer's dot on the 2D menu screen (the ray shows, the dot on the screen does not yet).
- `hud_distance_meters` and `hud_width_meters` away from their defaults.
- `KARTFRAME_MENU_CONTROLLERS=projected` (screen in the room layer): only run in the mock, no image checked.

## Install and first run

- The Mario Kart Wii library art and the dock icon after a Steam restart, on a Frame that did not install them
  from this repository.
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
- Edit controls and the Steam Frame controller diagram (2026-12-01). In the headset, not yet: the diagram on the
  panel (guide and Edit controls, buttons lighting up), binding by pressing a controller button, the left bumper as its
  own action (`frame_left_bumper`; X alone is `frame_item` now), and the Frame guide drawn on the page instead of the old
  3D callout band. Tested on the desktop: `mkw_frame_controls_tests` (defaults, rebinds, key parsing, swap switches
  ignored for Frame controllers, Wii Remote mode buttons); `mkw_md3_menu_tests` (the drawing's parts and sides);
  `menu-rows-test.sh` (three Edit controls rows, one per section, write `vr_frame_gamepad` / `vr_frame_wii_remote` and
  restore); the F10 window by XTEST in a mock run (Gamepad Y bound to Drift: `y = "drift"`, `right_bumper = "none"`;
  Reset to defaults put both back; Wii Remote mode Menu bound to Pause (Plus): `menu = "plus"`; Done). The old ImGui page
  lists the same table (it reads `RuntimeConfigFile::Mutable()`); its tree was not opened in a mock run.

## Crash reports

- On the Frame (arm64): the host stack in a real crash file, the build id link flag through a new kit, the crash
  question panel in VR, and Send report to the real Sentry project from the wrapper. On the desktop (x86-64):
  `mkw_host_stack_tests` (a real SIGSEGV and SIGABRT, the record's stack and build id), `mkw_crash_prompt_tests`
  (the question and its answer file) and `frame/test-wrapper-crash-report.sh` (crash, question, Send report and
  Don't send through kartframe.sh, to a Sentry stand-in on 127.0.0.1) pass, and a desktop mock run shows the question.
- Sentry naming the functions from `frame/upload-symbols.sh` for a player's build (same build id as the owner's?).
