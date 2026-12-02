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
- Edit controls on the game's controller (2026-12-01, lane/edit-controls; replaces the action list and the Steam Frame
  diagram). In the headset, not yet:
  - Gamepad and Wii Remote + Nunchuk pages on the panel: the GameCube and Wii Remote + Nunchuk drawings, the chips,
    a line to the chip under the ray, chip tooltips;
  - choosing a chip with the trigger, then answering with each kind of source: A, B, X, Y, Menu, a bumper, a trigger,
    the D-pad; a swap (e.g. GameCube X given the right bumper: R gets Y); the countdown and the 6 s give-up;
  - Cancel with the trigger on it, and A on it; the trigger anywhere else binds the trigger; the button that answered
    does not also click what is under the ray;
  - in a race: the new bindings (a trigger on GameCube B reverses with the accelerator held; GameCube Y and Z when given
    a button); Wii Remote + Nunchuk Menu pauses (Plus); the right trigger alone accelerates and A, rebound, no longer
    does (the accelerate action is bound to both);
  - the game's menus: the triggers still only point and select (they never confirm or go back);
  - an old Config.toml from the headset (action layout) converted with the same buttons;
  - the controls guide page with the game controller and callouts; the swap rows hidden with Frame controllers and
    shown with other VR controllers.
  Tested on the desktop: `mkw_frame_controls_tests` (default and converted tables press what the old layout pressed,
  for every source alone, with either trigger held and with the grips; Baiji VR's swap, cancel, countdown and Wii
  Remote cases for the state machine; a source never presses two controls after 500 random swaps);
  `mkw_vr_config_tests` (old and new Config.toml sections); `mkw_md3_menu_tests` (chip clicks, a disabled place, the
  drawings stay in their area); `menu-rows-test.sh` (68 rows); the F10 window in a mock run (XTEST clicks on
  Controls, Edit controls and the GameCube X chip, then MOCK_XR_PRESS of the right bumper: the log has `Gamepad X <-
  Right bumper` and `Gamepad R <- Y`, Config.toml `gc_x = ["right_bumper"]`, `gc_r = ["y"]`, the page shows the swap).
  Not driven on the desktop: Cancel under the pointer (trigger or A), the countdown on screen, Reset to defaults.

## Crash reports

- On the Frame (arm64): the host stack in a real crash file, the build id link flag through a new kit, the crash
  question panel in VR, and Send report to the real Sentry project from the wrapper. On the desktop (x86-64):
  `mkw_host_stack_tests` (a real SIGSEGV and SIGABRT, the record's stack and build id), `mkw_crash_prompt_tests`
  (the question and its answer file) and `frame/test-wrapper-crash-report.sh` (crash, question, Send report and
  Don't send through kartframe.sh, to a Sentry stand-in on 127.0.0.1) pass, and a desktop mock run shows the question.
- Sentry naming the functions from `frame/upload-symbols.sh` for a player's build (same build id as the owner's?).
