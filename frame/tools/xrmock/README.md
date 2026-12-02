# xrmock

A mock OpenXR runtime for testing the frame loop of `xr_app.cpp` without a
headset, and a script that compares what two builds do against it.

- `build.sh [out dir]` builds `libxrmock.so` and `runtime.json` (select it with
  `XR_RUNTIME_JSON=<out>/runtime.json`). Needs clang and the OpenXR headers of
  `third_party/openxr`.
- `trace-compare.sh <trace A> <trace B>` compares two traces of `frame/tools/mockrun.sh` runs
  (`MOCK_XR_TRACE`): the setup line by line, the frames as the share of compositor cycles
  following each call pattern (a game run's timing differs from run to run).
- `xrmock.c` is the runtime (frame clock, call-order checks, trace, settings
  by `MOCK_XR_*` environment variables, listed in its header comment).
- `xrmock_gfx.h` is the seam to the graphics API; `xrmock_gles.c` is the GLES
  side (swapchain images are textures of the app's EGL context).

## Vulkan

`xrmock_vk.c` is the Vulkan side (`XR_KHR_vulkan_enable2`): the app's instance
and device are made through the mock with the app's own loader, swapchain
images are VkImages on the app's device, handed out in
`COLOR_ATTACHMENT_OPTIMAL`. KartFrame always binds Vulkan.

Checks, as `ERROR` lines in the trace and a summary on stderr at the end of
the session (`xrmock: summary ...`):

- acquire, wait and release in order per swapchain (both APIs);
- Vulkan: no swapchain with mip levels (SteamVR on the Frame allocates
  memory for level 0 only; writing the others corrupted other images);
- Vulkan, with `MOCK_XR_BUSY_MS=<ms>`: exact where the swapchain memory can be
  host visible (the Frame): a sample of the released image's bytes is taken at
  the release, an empty submission marks the queue, and once the GPU passed the
  mark the sample is taken again; a change means the GPU was still writing the
  image when it was released. Unrelated work in the queue does not count.
  Elsewhere, at each release the mock waits for the
  app's queue to go idle; longer than that means work was still queued. Off
  by default: the app records and submits the next set before it releases
  the last (its own check, per image against the timeline, logs
  "released after a wait in the release itself"). `PETARI_NO_GPU_WAIT=1` in
  the app is the negative test of the app's check;
- both eyes of a projection layer come from one `xrLocateViews` (the head
  turns slowly, so views located for different times differ), and how many
  refreshes before the display time submitted that locate was made for.

A Vulkan session makes one set of eye swapchains (three with GLES) and
transfer usage on the UI layers, so its setup trace differs from a GLES one;
`trace-compare.sh` stays a GLES-against-GLES check.

KartFrame additions: `XR_KHR_convert_timespec_time` (with `MOCK_XR_TIME_OFFSET_S` XrTime is
not CLOCK_MONOTONIC), the recommended eye size of the Frame (1728x1728, `MOCK_XR_EYE`),
`xrRequestDisplayRefreshRateFB` honoured before the session begins unless `MOCK_XR_HZ` is set,
focus blips (`MOCK_XR_FOCUS_BLIP=<ms>[@<s>]`), a current interaction profile
(`MOCK_XR_PROFILE`), and a second summary line counting frames that showed newly released eyes
(and for which display time their one locate was made) apart from repeated layers.

Lane G additions:

- `MOCK_XR_STAMP=1` (mockrun also sets the game's `KARTFRAME_FRAME_STAMP=1`): the game writes the
  display time an eye set was located for and the eye into a 256x12 pixel block of each eye image;
  the mock copies the block out at every release and, for every projection layer, compares it with
  the locate the layer's poses came from ("xrmock: stamps" line; a mismatch is an ERROR). This is
  the exact check that a shown image and the poses submitted with it belong together. Lane P: the
  block is 64x15 pixels, one pixel a bit, and also carries per eye the packet, eye orientation and
  frustum that eye's uniform fill wrote; "xrmock: pose stamps" compares them with the layer's
  submitted pose and field of view and the two eyes of a set with each other (any difference is an ERROR).
- `MOCK_XR_PREDICT_JITTER=<ms>`: predictedDisplayTime off its refresh by up to +-ms (deterministic);
  an app that ends a layer with another display time than its poses were located for shows up as
  "for an earlier one / a later one" in the summary.
- Display times must increase from one xrEndFrame to the next (ERROR otherwise).
- `MOCK_XR_FOV=l,r,u,d` (degrees, left eye; the right mirrors it), default an asymmetric
  Frame-like -52,44,48,-52; `sym` restores the old symmetric one.
- `MOCK_XR_GAZE=<yaw deg>,<pitch deg>`: an eye gaze (XR_EXT_eye_gaze_interaction) that looks that far from the head (yaw + left, pitch + up), active, valid and tracked, and the system reports eye tracking; `,<sweep deg>,<period s>` after them swings it left and right. Unset: the gaze action is inactive, its space is not valid, and the system reports none. `MOCK_XR_GAZE_UNSUPPORTED=1` keeps the gaze but has the system report no eye tracking (as a runtime that only finds out later).
- `MOCK_XR_HANDS=1`: controllers held in front of the player; `MOCK_XR_PRESS=<path>@<s>/<every s>`
  (several separated by `;`): scripted presses on the Frame controller profile (mockrun sets
  MOCK_XR_PROFILE for it), e.g. `/user/hand/right/input/a/click@20/1.5` to walk through menus.
- `MOCK_XR_HAND_MOVE=<dx>,<dy>,<dz>@<from s>/<to s>`: the right hand moves that far (metres) between the
  two times and stays there, e.g. to carry the settings panel with a held grip
  (`/user/hand/right/input/squeeze/value` in MOCK_XR_PRESS).


Lane H additions:

- Defaults that match SteamVR on the Frame (third headset session): the Frame's own per-eye fields of
  view (`MOCK_XR_FOV` still sets a mirrored pair), `predictedDisplayTime` 3 refreshes after the
  wake-up (`MOCK_XR_LEAD`; SteamVR's lead was 25 to 27 ms at 120 Hz) and 0.02 ms prediction jitter
  (`MOCK_XR_PREDICT_JITTER=0` turns it off).
- End-time check: every `xrEndFrame` must carry the `predictedDisplayTime` of the `xrWaitFrame` its
  `xrBeginFrame` followed; anything else is an ERROR ("xrmock: end times" line).
- The head rises 0.1 mm a second, so no two locates share a pose (the sway alone repeats about its
  peaks, and the pose check then matched a twin locate: false "image rendered for a display time
  183 ms after" errors).
- `MOCK_XR_DUMP_STEP` (1: full-resolution dumps); dump files are named by the dump time to a tenth of
  a second.
