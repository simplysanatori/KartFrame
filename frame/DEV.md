# KartFrame development notes (lane 0)

## Build

    frame/build-dawn.sh                      # once: patched static Dawn into ~/.cache/kartframe/dawn/<rev>-<patch hash>/
    ~/Games/KartFrame/kfbuild.sh <worktree> WiiCompiled      # the game, binary build-linux/kartframe
    KF_CONFIGURE_ONLY=1 ~/Games/KartFrame/kfbuild.sh <worktree>   # configure only (no lock)

`kfbuild.sh` takes the shared build lock, uses ccache (~/.cache/ccache-kf), links the worktree's
`generated` to the development translation (`~/Games/KartFrame/data/generated-dev`, never committed),
and passes the newest Dawn package (or `KARTFRAME_DAWN_DIR`) as `-DMKW_DAWN_PACKAGE_DIR`. The project
only accepts `CMAKE_BUILD_TYPE=Release`. The translated shards are the heavy part;
`MKW_TRANSLATED_COMPILE_JOBS` (default 3 in kfbuild) caps how many compile at once.

The CMake wiring for Linux: OpenXR on by default, pinned Vulkan headers and the pinned static OpenXR
loader (vendored jsoncpp) are fetched, the patched Dawn package is linked statically (its
`AuroraDawnVulkan*` ABI resolves at link time), SDL3 is built from source (audio: ALSA, JACK, PipeWire,
PulseAudio loaded at run time, plus dummy; video: Wayland, X11, KMS/DRM, offscreen, dummy). The shard
manifest and the blob assembly of a translation made elsewhere are relocated at configure time.

## Where the runtime looks for things

Executable `kartframe` (target `WiiCompiled`). Its resources (`dsp_coef.bin`, `initial_pipeline_cache.db`,
`wii_bootstrap/`, `resources/`) are copied next to it in the build directory and are found next to the
executable.

User state, from `runtime_config.h`:

- Normal install: `$XDG_DATA_HOME/WiiCompiled` (default `~/.local/share/WiiCompiled`), holding
  `Config.toml`, `NAND/`, `Cache/`, `Logs/`.
- Portable: a file `portable.txt` in the executable's directory or up to a few parents makes
  `<that dir>/UserData` the root instead.
- `Config.toml` is created with defaults on first start. The game files are not found automatically:
  `[paths] dvd_root` must name the extracted DATA directory (the one holding `sys/fst.bin` and
  `files/`); a relative value is relative to the Config.toml. `[paths] nand_root` is optional; when it
  is absent the managed NAND is `<state dir>/NAND` (the licence is made in-game on first boot).
- `[vr] enabled = true, required = false` (defaults) try OpenXR and fall back to the desktop renderer.
  The OpenXR loader reads `~/.config/openxr/1/active_runtime.json` (SteamVR) unless `XR_RUNTIME_JSON`
  is set. `[vr] force_steamvr` does nothing on Linux.
- The program takes no command line arguments.

## Tools and runs

`frame/tools/mockrun.sh [--flat] [--seconds N]` runs the game against the mock runtime (xrmock) or flat,
headless: a private Xvfb for the window (Dawn needs a window surface to pick the adapter),
`SDL_AUDIO_DRIVER=dummy`, and `KARTFRAME_HEADLESS=1`, which makes aurora skip configuring and
presenting the desktop swapchain (it renders into an offscreen texture and logs a frame count). The
scratch user state is `~/.cache/kf-mockrun/data/WiiCompiled`. It aborts when the mock runtime file is
missing or empty and when a game is already running. Never run the game with the real runtime from an
agent. Known facts: Valve's implicit OpenXR layer `XrApiLayer_VALVE_fdm_injection` is loaded in front of
the mock; the mock offers no `XR_KHR_convert_timespec_time` yet, so the game logs "no clock
conversion"; abseil, zlib, libpng and freetype are built static from pinned sources (AURORA_VENDOR_THIRD_PARTY); the binary needs only glibc, libstdc++ and libgcc_s.

## Pacing knobs (lane A)
Config `[vr] frame_pacing = auto|inline|pipelined` (auto = pipelined, measured) and `refresh_rate`
(120; requested in-app only when SteamVR offers exactly that rate, else the wrapper's per-app key
decides; lane AG: the wrapper reads it from Config.toml, sets it as the per-app rate and exports it as
KARTFRAME_REFRESH_HZ, so SteamVR and the game agree; 90 or 120). Eye size: pixels = 2160 (the panel) x `[vr] eye_resolution_scale` (default 0.8 = 1728 = SteamVR's Auto on this GPU).
The wrapper resolves it (KARTFRAME_EYE_PX exact pixels, else KARTFRAME_RENDER_SCALE for one launch, else the config, else
an old `render_scale` x 0.8), sets it as resolutionOverride and exports KARTFRAME_EYE_PX, which the game renders as is. The
runtime logs `view size: recommended ... -> eyes ...` at start. Mock: MOCK_XR_EYE, MOCK_XR_HZ (the OpenVR
stub's fake grid follows MOCK_XR_HZ too); frame/perf/LANE_AG.md has the matrix. Menus are a quad layer fixed in the room (menu_shader_quality 0), the first-run guide is
projected. Env: KARTFRAME_PACING overrides the mode; KARTFRAME_REFRESH_HZ the rate;
KARTFRAME_PACING_MARGIN_US (1000) is kept free before the deadline for release + xrEndFrame;
every refresh always by default (a late set repeats the retained layer, which SteamVR reprojects;
half rate is 60 Hz content shown twice, the judder H1 rejected); KARTFRAME_HALF_RATE=1 always every
second refresh (measurements), =auto drops after more than 5 % late over 30 s and stays there for
the session; KARTFRAME_PACING_DEBUG=1 per-set timelines;
KARTFRAME_NO_GPU_WAIT=1 negative test only. KARTFRAME_RELEASE=idle (lane U, headset A/B) drains Dawn's
queue (vkQueueWaitIdle under the queue guard) right before each set's releases and its xrEndFrame, so
SteamVR's client submissions there never wait behind our next set's GPU work; logs `release idle
drain` every 10 s (frame/perf/LANE_U.md). The wrapper sets TU_DEBUG=sysmem (the race holds 120 Hz at
1728 only with it; the shading rate attachment works in sysmem too) unless KARTFRAME_FOVEATION_PATH=fdm with
[vr] foveated_rendering on (Turnip drops density maps in sysmem); KARTFRAME_SYSMEM=1/0 forces it. Log line per second:
`vr pacing: t= hz= mode= ticks= rendered= interpolated= late= missed= repeats= gpu_ms=p50/p99 encode_ms=p50/p99`
(format in runtime/include/vr/openxr_diagnostics.h); session-report.py reads it with vrtiming.log.
Mock: MOCK_XR_BUSY_MS (exact released-unfinished check; lane U: plus the strict check, bytes at the
release against the next acquire, and `release queue scN` lines: how long a submission made inside
xrReleaseSwapchainImage waits behind the app's queued GPU work, per swapchain and frame parity), MOCK_XR_FOCUS_BLIP=<ms>[@<s>],
MOCK_XR_PROFILE, MOCK_XR_EYE, MOCK_XR_TIME_OFFSET_S, MOCK_XR_DUMP=<dir> (released images as PPM at
MOCK_XR_DUMP_AT seconds); mockrun seeds welcome/tutorial done so the demo race starts by itself
(KF_MOCKRUN_INTRO=1 shows them). KARTFRAME_FPSLOG=1 logs the game frame rate every 5 s;
KARTFRAME_SYNC_WINDOW=1 restores aurora's per-frame SDL_SyncWindow (10 ms a game frame on X11);
KARTFRAME_HUD_CLIP=0 stops clipping the race's 2D layer to the frame and the game's scissor.

## Lane G switches
KARTFRAME_SCENE_CLOCK=0 restores the old interpolation rule (scene sampled at the display time;
with pipelined pacing that pinned the weight to the newest frame). KARTFRAME_END_TIME=cycle ends
layers at the cycle's predicted time instead of their poses' locate time. KARTFRAME_MENU_ENV=over
puts the menu environment layer (controllers, lasers) over the screen quad; =0 turns it off.
KARTFRAME_FRAME_STAMP=1 (tests) stamps each eye image with its locate time. Mock: MOCK_XR_STAMP,
MOCK_XR_PREDICT_JITTER, MOCK_XR_FOV (default Frame-like asymmetric), MOCK_XR_HANDS, MOCK_XR_PRESS
(scripted presses; frame/perf/hudrace.sh drives a real Grand Prix race). Log lines: "vr display
times" and "VR interpolation weights" every 10 s, eye fields of view once. Details in frame/perf/H2.md.

## Lane H switches
KARTFRAME_END_TIME=locate (lane G's rule; default now: each frame's own predicted time).
KARTFRAME_THREADPRIO=high|nice|off (game, pacing, frame worker, GX and GPU watcher threads at up to
nice -15 through RealtimeKit), KARTFRAME_UCLAMP=0 (no utilization clamp; by default the game thread
runs on the big core). KARTFRAME_FULL_VIEW_FADES=0 keeps full-frame fades on the screen (default:
across the whole eye; about 0.3 ms GPU a set). KARTFRAME_COPY_TRIM=0 keeps the minimap copy's last
columns (default trims them: removes the thin line by the map). KARTFRAME_MENU_ENV defaults to
over (controllers and laser over the screen quad, alpha blended); =under is lane G's order.
KARTFRAME_LOG_2D_QUADS logs large 2D rectangles (to find the Blooper ink later). Mock: MOCK_XR_LEAD
(display lead in refreshes, default 3 like SteamVR), MOCK_XR_DUMP_STEP, MOCK_XR_DUMP_ALPHA,
MOCK_XR_HANDS=high. Details in frame/perf/H3.md.

## Lane I switches
KARTFRAME_SINK=srgb|copy|blit: how eyes reach the swapchain (default srgb: an sRGB-decoding draw
through an sRGB view, so the swapchain needs no MUTABLE_FORMAT and the driver can compress it; copy is
the old path). KARTFRAME_DIRECT_EYES=0|1 forces rendering straight into the swapchain images (by default
measured per session; never applies with the srgb sink). KARTFRAME_MONO_FULL=1 and
KARTFRAME_NATIVE_CLIP=0 restore the full native race render (by default it stops after the last copy
the eyes sample and is clipped to it; the desktop window is black during races). KARTFRAME_FPSLOG=2
logs a per-segment GPU profile (frame/perf/gpuprof.py tabulates it). Mock: MOCK_XR_MUTABLE=0.
Details and the profile in frame/perf/RACE120.md; A/B pairs with frame/perf/abgp.sh.

## Lane J switches
KARTFRAME_EYE_PAIRS=2..8 (lane J set 6; back to 2 for the old loop, 3 for sets ahead): eye swapchain pairs the per-refresh sets rotate through; a pair is
acquired again only after the frames that showed it are well past SteamVR's composition (the sixth
session's recording showed one eye at a time re-showing an image 3 to 4 refreshes old with two pairs).
KARTFRAME_FRAME_LOG=1 writes one XRF line per frame (wake-up, end after wake-up, pair, image per eye,
display step). Mock: MOCK_XR_COMPOSITE_MS and MOCK_XR_COMPOSITE_SELECT=spec|lazyrel|lazyacq model when
SteamVR picks each eye's image. frame/perf/panels/analyse.sh SESSION_DIR analyses a KARTFRAME_RECORD=raw
recording per eye (stale and held refreshes, eyes out of step) in about 4 minutes; see frame/perf/PANELS.md.
The wrapper takes one-launch settings from KARTFRAME_HOME/session.queue/*.env in name order when no
session.env is waiting.

## Lane K switches
The default `pipelined` loop renders each set two refreshes ahead and ends every frame at SteamVR's
wake-up with the newest finished set (else the retained layer), never waiting inside the cycle.
KARTFRAME_PIPELINED=wait restores the old one-set-at-a-time loop. KARTFRAME_EYE_PAIRS defaults to 3 with
sets ahead (3 to 8) and 2 with wait. KARTFRAME_AHEAD_START_US delays each set's start after the wake-up.
KARTFRAME_END_DELAY_US (test only, default 0, max 8000) sleeps that long after the wake-up before the frame is ended (same
set; the next set starts at the wake-up, before the sleep); the XRF e= field and end_late= then show the lateness by design.
The pacing line ends with dropped= (finished sets released unshown) and end_late= (ends more than 1 ms
after the wake-up). Mock: MOCK_XR_LATE_END_MS (1.5) models late ends; KF_MOCKRUN_END_GATE=<percent>
fails a run with more late ends. Details: frame/perf/H7.md.

## Lane L and M switches
KARTFRAME_FRAME_LOG=1 now also writes an XRS line per set (the scene state each eye's draws used:
weight, game-frame pair, draw counts; the mock compares the eyes) and an XRE line per locate (each
eye's offset from the head and its change since the last locate), plus a per-second "vr eyes" summary.
KARTFRAME_EYE_OFFSETS=located|fixed (default located): fixed renders and submits each eye at the head
pose with the median eye-to-head offset and field of view of the first 120 focused locates, so
per-refresh eye motion from the runtime cannot reach the images. KARTFRAME_AHEAD_REFRESHES=1|2
(default 2): locate sets one refresh ahead (sets then do not fit a refresh in races: about half late).
Session plan: frame/perf/session-h9/README.md.

## Lane O switches (the hand-over GalaxyFrame's way)
KARTFRAME_XR_FORMAT=rgba|bgra (default rgba: eye swapchains VkFormat 43, the sRGB draw swizzles),
KARTFRAME_XR_USAGE=galaxy|kart (default galaxy: COLOR_ATTACHMENT | SAMPLED), KARTFRAME_END_LOCATE=1|0
(default 1: one more locate for the frame's own time before ending it, race frames), and
KARTFRAME_XR_EXTENSIONS=galaxy (GalaxyFrame's extension list: drops hand steering, other headsets'
profiles and the clock conversion; default stays KartFrame's). Mock: MOCK_XR_TRACE_DETAIL=1.
Comparison and remaining candidates in frame/perf/H9.md.

## Lane P instrumentation
With KARTFRAME_FRAME_LOG=1 the XRS line carries XRP fields (per eye: the packet used, the pose
written, the frustum, draws filled from another packet; same=1 when the eyes agree), "VR eye poses
(10 s)" and "VR eye uniform probe (10 s)" summaries (KARTFRAME_UNIFORM_PROBE=1 for the probe alone);
the stamp is a 64x15 one-pixel-per-bit block; the mock reads back and decodes before its xrWaitFrame
sleep so end-after-wake-up is not inflated. In the mock both eyes always used the same packet and pose.

## Lane Q switches
KARTFRAME_RACE_QUAD=1|cycle|0 (default 1: a transparent 16x16 quad listed after every projection-only
layer; cycle also acquires and releases one of its images every frame), KARTFRAME_FIRST_WRITE_BARRIER=
all|dawn (default all: GalaxyFrame's ALL_COMMANDS / MEMORY_WRITE to MEMORY_READ|WRITE barrier on every
image of a set before its writes, submitted by the bridge). XRF lines end in n=<layers>; xrmock prints
"layer lists per xrEndFrame". Plan: frame/perf/session-h11/README.md.

## Lane R switches (the pose check, and the two levers)
GalaxyFrame's pose check (notePoses) runs at every xrEndFrame with located views: lane O's end locate
(one xrLocateViews for the frame's own display time, in the layer's space, after the release) is now
that check's locate, made in race and menu frames alike (lane O: race only); KARTFRAME_END_LOCATE=0
still leaves it out. Every 5 s, and when the scene changes, in GalaxyFrame's words plus the scene and
the locate's own cost: `vr: views of N sets: M for the display time they went out at (off X ms avg, Y
max); against a locate then: left eye A mm B deg avg, C mm D deg max; right eye ...; eye distance
E-F mm; race|menus, S s; that locate G ms avg H max` (frames that show a new set, each once, as
GalaxyFrame counts them). `vr: poses predicted ahead (N sets, S s, race|menus): display time minus the
set's locate p50 X ms, max Y` (every set, at its start; sets ahead: two refreshes plus SteamVR's lead).
XRF lines end in aL=/aR= (degrees between each eye's rendered pose and the check's locate, every frame;
-1 not checked). session-report.py shows both per scene. KARTFRAME_AHEAD_REFRESHES=1 now starts the
next set at the wake-up before the frame is ended (GalaxyFrame's order) without waiting for Aurora
(a set still being encoded: the start waits after the end as before), with 4 eye pairs by default.
KARTFRAME_SUBMIT_POSE=fresh|rendered (default rendered): fresh submits race frames that show a new set
with the check's poses (the images stay as rendered; repeats of the retained layer keep their own).
Mock: MOCK_XR_STAMP=fresh checks such layers (poses from a locate for their own display time; each
image against the locate of its own stamp: "fresh-pose stamps"). Plan: frame/perf/session-h12/README.md.

## Lane S switches (mock only)
MOCK_XR_SWAY=<deg>,<period s>[,<from s>] sizes the head's sway (default 17.19,2) and holds the head still
until <from>. MOCK_XR_PRESS=<path>@<start>/<every>/<hold s>/<until s> holds a press longer (1000/1000:
held from <start> on, e.g. A to drive) and stops it at <until>. MOCK_XR_DUMP_QUEUE=<slots> dumps eye
images without stalling (blitted down to 1/MOCK_XR_DUMP_STEP, written when the dumps pause for 0.3 s);
every MOCK_XR_DUMP writes <dir>/index.txt (file, swapchain, frame, and with MOCK_XR_STAMP the eye, the
display time and the scene words). frame/perf/mockdump/dumprace.sh NAME records 240-set windows of a race
(head still, standing with the sway, driving); frame/perf/mockdump/zigzag.py DIR applies H7's zigzag
rule, a betweenness test and a lagdiff per eye (ZZ_INJECT=2: positive control, ZZ_TRACK=1: positions).
Results: frame/perf/LANE_S.md; next: frame/perf/session-h13/README.md.

## Lane T (session 13: the recorded race images through xrprobe)
`frame/tools/xrprobe/xrprobe.c --replay DIR` plays a dumprace.sh recording's eye images at their recorded
poses and fov (one set per refresh by display time; `--replay-window standing|driving`, `--replay-offset`,
`--replay-pairs 3` KartFrame's sets ahead, `--replay-quad` the race quad, `--replay-hold 2`). Build:
`cmake -S frame/tools/xrprobe -B ~/.cache/kf-xrprobe -G Ninja -DCMAKE_C_COMPILER=clang` (OpenXR headers from
GalaxyFrame's tree, or -DOPENXR_INCLUDE=...), then the build under the KartFrame lock. `replay-case.sh N`
runs case N (1..6); `frame/perf/session-h13/queue.sh BINARY RECORDING` queues the six as KartFrame launches
(KARTFRAME_EXE in a session.queue file, recorded). Headless: `PROBE_MOCK=1 PROBE_SET=replay run-probes.sh`
(the mock runtime, detailed trace per case), then `frame/perf/session-h13/replaycheck.py DIR`.

## Lane W (the compositor's phase beside the app's timeline)
KARTFRAME_VRTIMING_FRAMES=1 (wrapper session.env) makes frame/tools/vrtiming.py also write vrframes.log in the
session folder: one F line per SteamVR compositor frame (index, m_flSystemTimeInSeconds, presents, mispresented,
dropped, reprojection flags, then waitgetposes / posesready / frameready / update start / update end / render
start in ms after that frame's system time, compositor cpu and gpu ms), a P line per poll (CLOCK_MONOTONIC,
_RAW, BOOTTIME read around IVRSystem::GetTimeSinceLastVsync, its counter, the newest frame), G lines for frames
missed between polls (polls every 0.25 s, 128 frames kept by SteamVR: none expected). About 45 MB an hour.
XRF lines now end in m=<wake-up, CLOCK_MONOTONIC ms> r=<release after the wake-up, ms, -1 none> t=<predicted
display time, CLOCK_MONOTONIC ms via XR_KHR_convert_timespec_time>; the end is m + e. One "XRF clock:" line
says how t= was converted. `python3 -I frame/tools/phase.py SESSION_DIR...` prints, per launch, (A) SteamVR's
own app timings against its vsync reference (frame ready, poses ready, the margin to the compositor's update
start) and (B) the app's wake-up, end, release and display time minus the nearest compositor anchor (vsync,
update start, render start), with histograms in 0.25 ms bins and a drift table (--every S, --all, --hist all).
Headless check of the logger: a stub libopenvr_api.so via KARTFRAME_STEAMVR_DIR (frame/perf/LANE_W.md).
The lock design and its risks: frame/perf/LANE_W.md; next session: frame/perf/session-h19/README.md.

## Lane X (the end locked to the compositor's grid, test only)
KARTFRAME_END_PHASE=after[:us]|before[:us] (default off; in the wrapper's session.env, which also reaches
frame/tools/vrtiming.py) times each frame's end against SteamVR's compositor instead of the wake-up: the helper polls
every 0.1 s and publishes the newest vsync (CLOCK_MONOTONIC), the period and the update window's start p5/p50 and end
p50/p95 as a 64-byte record (atomic rename) at KARTFRAME_PHASE_FILE (default $XDG_RUNTIME_DIR/kartframe-phase.bin);
the pacing thread re-reads it at most every 50 ms (about 1 us a read) and ends at vsync + update end p95 + us (after,
300) or vsync + update start p50 - us (before, 1500), bounded by the cycle's deadline, keeping lane V's order (next
set started at the wake-up, 4 pairs). No fresh grid (missing, older than 0.5 s, period 1 % off): KARTFRAME_END_DELAY_US,
or 4000 us. Log lines "end phase:" (mode, every switch, the achieved phase every 10 s). phase.py view C classifies
every end against its refresh's update window (before / inside / after, SteamVR's presents per class) and view D
prints the game's lines. Mock: mockrun.sh runs the helper against frame/tools/openvr-stub.c (STUB_UPDATE_MS,
KF_MOCKRUN_STUB_UPDATE_MS, KF_MOCKRUN_PHASE_SECONDS) with MOCK_XR_ALIGN_US. Analysis: frame/perf/LANE_X.md; next
session: frame/perf/session-h20/README.md.

## Lane AC switch (resident geometry, off by default)
KARTFRAME_RESIDENT_GEOMETRY=0|off (default) | deindex | cache | 1|on|native, or Config.toml [video] resident_geometry
(the environment wins); KARTFRAME_GEOMETRY_CACHE_MB / [video] geometry_cache_mb (32). deindex resolves indexed vertex
attributes into flat aligned records as the FIFO is decoded; cache also keeps display lists that only draw resolved in a
persistent GPU buffer (validated by the guest-RAM write tracking, cleared at race exit); native draws the cached lists
through real vertex attributes. One startup line `resident geometry: mode= deindex= cache_mb= native_vertex_input= (source)`;
while on, every 10 s `Resident geometry (10 s, N frames), a frame: ...` (lists from the cache, native, resolved, left in
place and why, entries, MiB resident, retired/free blocks, volatile keys, staging high water, de-indexing stops, skipped
draws). The first race with it on compiles the new pipeline variants (they are then in the user's pipeline cache).
Test only: KARTFRAME_RESIDENT_GEOMETRY_TOGGLE=<start s>/<period s> switches the configured mode off and on live
(logged), for same-scene image checks. Unit test: mkw_geometry_cache_tests. Design and numbers: frame/perf/LANE_AC.md.

## Wrapper recorder (KARTFRAME_RECORD)
The recorder starts 8 s after the game and only if the game is still alive then; it runs in its own
session (setsid) and the wrapper stops it on every exit path (game exit, Steam's TERM/INT/HUP): SIGINT
and up to 30 s for the file, then TERM, then KILL, then a pkill on anything writing into the session's
panels.mkv. The log says "recorder stopped" or "recorder was never started"; a leftover
panels.mkv.part is logged with its size and left for the owner. frame/test-wrapper-recorder.sh checks
the four paths with a fake game and a fake framecorder (about 45 s).

## A/B tool (lane AD)
`frame/tools/abcompare.sh [--env-a K=V] [--env-b K=V] [--env K=V] A B` runs two builds (worktree, build dir or
kartframe binary) through frame/perf/run.sh and mockrun.sh (shared lock, headset and running-game checks), same
scripted Grand Prix (A presses until `--menu-until` 43 s, head still, hands fixed, kart standing), 100 s each, then
`abcompare.py` prints metric | A | B | delta: errors, sets/s, late %, GPU ms per set p50/p95 (race seconds outside the
dump windows, frame/perf/pacing-parts.py's rules), and the eye images: stamped dumps (MOCK_XR_STAMP, MOCK_XR_DUMP_QUEUE,
ten 1-2 s windows) paired by eye and scene position (the stamp's game frames since "entered RaceScene", plus the offset
at which the pictures best match: the race starts differ by a frame or two), per pair the share of pixels off by more than
`--tol` 2/255 and PSNR, the stamp corner left out, worst pair in worst.png (A | B | 16x diff). PASS needs 0 errors,
mean pair diff < `--max-diff-pct` 0.5, worst pair < `--max-worst-pct` 5, >= 20 pairs; `--gpu-delta-max MS` and
`--late-delta-max PCT` check a timing claim; `--rounds N` interleaves A B A B; `--keep` keeps the dumps (400 MB a side).
Limits: the mock cannot make the race frame-exact. Menu loading varies by multiples of 1.5 s (GO at about 44 s or 52 s),
the stamp's interpolation weights differ per run (hence the nearest-position pairing, +-0.05 frames), AI karts and the
kart's first coasting are only nearly repeatable, so moving scenes carry a noise floor: run `abcompare.sh X X` first and
read a change against it. GPU/pacing deltas of a few percent need `--rounds 2` or more (clock and thermals drift).

## Lane AH (the held item in the hand)
From iChris4's Wiicompiled_VR fork: in the first-person cockpit the inventory item (triples as copies, grow in,
shrink away, the golden mushroom squeezed on each use) is drawn in one hand, in the cockpit pass of each eye.
Config `[vr] cockpit_item_hand = "left"|"right"|"off"` (default right) and `cockpit_item_size` (metres across,
0.05-0.60, default 0.2), read by mkw_vr_first_person.cpp at start-up and at every race start (not in
runtime_config.h); env KARTFRAME_COCKPIT_ITEM_HAND / KARTFRAME_COCKPIT_ITEM_SIZE override them, and
KARTFRAME_COCKPIT_ITEM_TEST=<id>[:<count>] (tests) shows that item while the inventory is empty (PAL inventory
ids: 0 green shell, 1 red shell, 2 banana, 4 mushroom, 5 triple mushroom, 10 golden mushroom, 16-18 triple shells
and bananas; count 1-3). The models come from
the disc's Race/Common.szs at run time (log: "cockpit item: Race/Common.szs (N bytes) parsed in X ms").
`mkw_cockpit_item_data_tests <path to Common.szs>` audits all 15 models by hand. Results: frame/perf/LANE_AH.md.

## Lane AE (the Time Trial ghost in stereo)
Mario Kart Wii draws the ghost kart alone into the cleared EFB, copies colour and depth out, clears, draws the race
and blends the copies back with one orthographic quad whose depth comes from the depth copy (a native framebuffer
effect: one flat picture at the same place in both eyes, seen doubled). An eye now draws the ghost's perspective draws
in that quad's place with its own view, blended with a constant alpha and depth-tested against its world
(aurora common.cpp link_composite_source; gx.cpp: the stereoStencil bit 2 pipeline sibling). KARTFRAME_GHOST_MONO=1
keeps the flat composite; KARTFRAME_GHOST_ALPHA=<0..1> (0.5) the ghost's strength. Log lines "Time Trial ghost: pass
N ... is drawn by each eye" (once) or "... left flat (<reason>)" (up to 4). Details: frame/perf/LANE_AE.md.
Lane AM: the erase is the colour copy's scissored clear (copy 892x456 of a 939x528 EFB), now accepted;
KARTFRAME_PASS_DUMP=<n> logs the pass layout (`Pass dump:` lines) of the first n frames with such a composite
(frame/perf/LANE_AM.md).

## Lane AF switch (controllers in front of the menu screen)
KARTFRAME_MENU_CONTROLLERS=off|eyes|projected (default off: the environment layer under the screen's quad, which
hides the controllers and the ray where they overlap the screen). eyes (needs KARTFRAME_STEREO_PACKED=1, else off):
the screen's image goes into both halves of the packed pair and each half gets that eye's view of the controllers
and rays drawn in (projected from the eye onto the screen's plane, only what is between the eye and the screen);
two quads, XR_EYE_VISIBILITY_LEFT and _RIGHT, one half each. projected: no screen quad; the screen's image is drawn
into the environment projection layer (one more resample: softer text). The environment-ready log line names the
mode. Details and what to expect: frame/perf/LANE_AF.md.

## Lane AJ (game-thread CPU in Grand Prix; GX thread)
KARTFRAME_GX_THREAD=0|1 overrides `[video] gx_thread` for one launch (off by default on Linux): the host side of
GX (FIFO parsing, aurora's GX calls, draw recording) runs on the "MKW GX" thread, fed by an ordered command ring.
Anything on the game thread that reaches aurora's FIFO (fifo::drain) must go through GxThread::Post (it runs inline
when the thread is off); the nameplate depth/anchor hook did not, which corrupted the decode in every race.
KARTFRAME_CPULOG=1: one `cpulog:` line a second from a monitor thread (game ms/frame: wall, cpu, runq, pace, other
off-CPU; hook timers; the cores the game thread ran on; busiest threads run/wait ms per second @ last core; each
allowed core's clock with any cap; the hottest thermal zone). KARTFRAME_GAME_CORE=<n>|auto[:shared] pins the game
thread and keeps other threads off that core (unmeasured, default off). KARTFRAME_GX_SYNC=present (test only) drains
the GX thread at each present. KARTFRAME_INTERP_MAX_MS=<ms> keeps the interpolation pair across boundary gaps up to
<ms> rounded up to whole VI intervals (33: one missed retrace); default unset = 1.5 intervals. Wrapper:
`thermal.tsv` in the session folder (KARTFRAME_THERMLOG=0 off). Mock: KF_MOCKRUN_VIDEO adds [video] lines.
Details and numbers: frame/perf/LANE_AJ.md.

KARTFRAME_WORKER_LOCK=full|narrow (default full) sets how much of a refresh set the frame worker runs under the renderer
mutex; the `cpulog:` line ends with the lock-wait and worker-hold fields. Lock map, audit, fields and mock A/B:
frame/perf/LANE_AK.md. Headset comparison: frame/perf/session-h25/README.md.

## Foveated rendering (eye-tracked)
`[vr] foveated_rendering` and its ring keys (OPENXR.md, Foveated rendering). Switches: KARTFRAME_GAZE=<x>,<y> forces the
gaze as tangents of the head's view (0,0 straight ahead, x right, y up; 0.6,0.6 is the upper right), for an orientation
check or a run without eye tracking; KARTFRAME_FDM=0|1 launches without density maps or asks for them without eye gaze
(also turns their pipeline flag off/on); KARTFRAME_EYE_GAZE=0 does not ask for XR_EXT_eye_gaze_interaction (no maps
either); KARTFRAME_FOVEATION_PATH=vrs|fdm asks only for the shading rate attachment or only for density maps (default
both, the attachment wins; Android: debug.wiicompiled.foveation_path 0 both, 1 vrs, 2 fdm, default 2); KARTFRAME_FDM_DRYRUN=1 builds and caches maps without a device that has them (desktop, mock: never bound, ready
counted after one frame; =2 does the same with the moved maps below); KARTFRAME_FDM_OFFSET=0 keeps the cached maps on a
GPU that can move maps; KARTFRAME_FDM_LAYER=0 turns Valve's FDM injection layer off for an A/B. KARTFRAME_VRS_LOD=0
turns off the coarse-fragment mip compensation (OPENXR.md, Coarse fragments and mip levels), =all puts it on every
sample; KARTFRAME_VRS_DEBUG_RATES=<left>,<right> (rate indexes 0-4) shades each eye's whole image at one rate while
foveated (still only with a gaze and a level on). With xrmock's MOCK_XR_IPD=0 MOCK_XR_FOV=sym both eyes show one frame,
so `KARTFRAME_VRS_DEBUG_RATES=0,4` compares full rate with 4x4 pixel for pixel. xrmock:
MOCK_XR_GAZE=<yaw>,<pitch>[,<sweep deg>,<period s>] gives a tracked gaze pose (sweeping left and right) and reports eye
gaze supported (MOCK_XR_GAZE_UNSUPPORTED=1: not supported, gaze still there; the row then waits for "first valid eye gaze",
looked for while Off too). Log lines: "OpenXR eye gaze interaction enabled; the system reports eye gaze ...", "OpenXR foveation:
eye gaze enabled, so fragment density maps are asked for", "Fragment density maps: ...", "Foveation <level>: ..." on each
change, and every 10 s "OpenXR foveation gaze valid ..." and Aurora's "Foveation: gaze in ..." (maps made/reused/evicted,
ready delay, eyes foveated vs split, left eye gaze texel). Tests: `foveation_tests` (aurora, presets, maps, the cache),
`mkw_foveation_gaze_tests` (gaze to tangents, KARTFRAME_GAZE, the filter), `mkw_vr_config_tests` (keys, migration),
`foveation_tests` FoveationRates (the rate bytes per gaze, size and level, on the Frame's asymmetric eye too) and
`mkw_vrs_attachment_tests` (GPU: Dawn's attachment on a real device, each rate band read back from a hash-coloured
draw, High's rings, two rate sets in a row without a CPU wait, the mip level a coarse band samples with and without
the compensation, unbinding; skips without the feature).
Mock run: `MOCK_XR_GAZE=5,5,15,4 KARTFRAME_FDM_DRYRUN=1` with a race started; the cache settles at 0 made, all reused.
The desktop's NVIDIA has no VK_EXT_fragment_density_map, so binding, the image and GPU time are headset only.
Map memory: Turnip reads a map on the CPU when the eye pass ends, through the pointer it took when the map's memory was
bound, and vkUnmapMemory really unmaps on the Frame. Dawn sub-allocated the maps from its shared heaps and maps/unmaps a
whole heap whenever it writes a host-visible buffer in it, so the pointer went stale and the pass end faulted (the
headset crash of 2026-12-02 02:12, a race with High). Every map now has an allocation of its own (aurora_fdm.inc);
`mkw_fdm_allocation_tests` checks that through the Dawn patch's test mode on a CPU Vulkan device (lavapipe: the old way
192 unmaps of a map's memory, now none; on a discrete GPU it skips).
Moved maps: with VK_EXT_fragment_density_map_offset (Turnip has it) each eye target gets one map twice the eye's size
with the rings in its middle, and the eye pass ends with vkCmdEndRendering2EXT and an offset that puts that middle under
the gaze (multiples of 8 px). A new gaze is a new offset, not a new map: no upload, no ready delay. The colour and depth
attachments are made with the offset flag too (Turnip's depth needs it). Log: "one moved map per eye, left eye offset
x,y px" in the 10 s line. Without the extension the cached maps are the fallback.
Tiles: Turnip reads one density per GMEM tile, at the tile's centre. On the Frame a 1728 eye gets 576 x 448 tiles
(mock dump 2026-12-02 with the gaze at 1160,528: one 576 x 448 tile pair at 2x2 around it, everything else 4x4). With
moved maps Turnip slides the tiles with the offset, so every tile samples the same map spots, tile/2 + k x tile; the
rings sit at 1728, which is a tile edge across, so the tile under the gaze always samples 288,160 px off it: 2x2 where
I look, every time, on High (inner ring 173 px). Cached maps: full rate where I look for about 38 % of gaze positions (worked out from the tiles, not measured),
2x2 for the rest. So the wrapper keeps KARTFRAME_FDM_OFFSET at 0 (the game's own default is on). The fix is to put the
rings on a tile centre, but the tile size cannot be asked for (the Frame's Turnip does not expose
VK_QCOM_tile_properties; it comes from GMEM size and attachments and changes with eye_resolution_scale), and Turnip
has no knob for smaller tiles with a map (it picks the fewest tiles that fit GMEM; its tile divisor is off for FDM).
The route that is not tied to tiles: VK_KHR_fragment_shading_rate with a rate attachment, which Azahar VR uses on the
same GPU (High 42 -> 58 fps on KIU); in Dawn that would be a patch like the FDM one. Mock dumps 2026-12-02 (Frame,
High, gaze at 1160,528 and 1000,912): only the tiles around the gaze at 2x2, the rest 4x4, no full rate anywhere; a
desktop full-rate dump reads as full rate with the same block check.

## Settings menu
One Material 3 menu (`runtime/src/md3`, ported from Azahar VR) on the headset panel (left X + Y, or hold View) and in the
desktop's F10 window: eight tabs, rows built in `runtime/src/vr/md3_settings_menu.inl` on the same setters and config keys
as the ImGui menus. It is drawn on the CPU and uploaded as a texture (`aurora_imgui_add_dynamic_texture`) only when
something on it changed. Advanced mapping (Controls) opens the ImGui controller pages. KARTFRAME_LEGACY_MENU=1 brings back
the ImGui F10 bar and panel (and the ImGui welcome, guide and crash pages). Rows have no supporting lines: a row's
`tooltip` shows under the mouse or ray (disabled rows too, to say why), `restart` draws a restart icon. Stick left/right
(`settings_panel::Controls`, 0.6 push, repeat after 0.4 s every 0.12 s) steps the slider, segmented button or menu under
the ray, else the row last pressed. Tests: `mkw_md3_menu_tests [out.ppm]`; `frame/tools/menu-rows-test.sh` (mock run,
KARTFRAME_MENU_ROW_TEST: each row against `runtime/tests/md3_menu_rows.txt`, `--update` after adding a row). Full-page
renders of every tab, the crash, welcome and guide pages: KARTFRAME_MENU_RENDER=<dir> in a mock run (PPM, 1440 wide).
KARTFRAME_MENU_DESKTOP_DUMP=<dir> writes the F10 window's redraws and logs where it sits (for XTEST input on Xvfb).
xrmock's MOCK_XR_AIM=<yaw>,<pitch> turns the right hand (14.7,6.4 points at the crash page's Send report).
Fonts: `frame/tools/make-md3-fonts.py`.
Steam Frame controller buttons: `runtime/include/vr/frame_bindings.h` holds, per controller mode, which Steam Frame
buttons press each control of the game's controller (Gamepad: the GameCube controller; Wii Remote + Nunchuk: the remote,
its Nunchuk and a Shake). Sources are A, B, X, Y, Menu, the bumpers, the triggers and the D-pad; the grips, sticks, stick
clicks and View keep their jobs (View tap: GameCube B in Gamepad mode, Wii Minus in Wii Remote mode). The defaults are
Baiji VR's Steam Frame profiles (`Data/Sys/Profiles/GCPad/Steam Frame GameCube.ini`, `Wiimote/Steam Frame Wii Remote +
Nunchuk.ini`). A, B, X and Y in the tables are face slots, as Azahar VR's `Control::A`..`Y`: Face buttons (`[vr]
face_buttons = "position"` (default) or `"label"`) says which Frame button is in each. By position slot A is the Frame's
B, slot B its A, slot X its Y, slot Y its X; by label each is its own. `frame::SlotView` swaps the inputs before
`frame::Map` (a trigger on GameCube B reverses: B with A and R let go; L and R are analog from their sources, clicked
past half) and `frame::RemoteButtons`/`frame::ShakeHeld` read the tables, so flipping the setting never rewrites them;
the menus' own pointing and the settings panel read the buttons as printed. A button on Shake adds Dolphin's default
shake (6 Hz, 10 cm, cut to 3.4 g; `frame::ShakeAcceleration`) to the remote's motion in `PublishWiiRemote`. Saved in
Config.toml, every target of a mode at once: `[vr_frame_gamepad] gc_a = ["a"]`, `[vr_frame_wii_remote] wii_b = ["b",
"right_trigger"]`. A section without target keys is the 2026-12-01 layout (`a = "accelerate"`, one key per button,
only changed ones) and is read by `frame::ReadTable`: unchanged (or no section) it is today's defaults; changed, the
buttons keep their jobs in the slots they are in by position, the triggers keep their old fixed jobs, and Wii Remote
Menu becomes Plus unless the file gave Menu a job. A button can be in several targets' lists and presses all of them;
a target with no key gives up the default buttons that keys name. Share buttons (`[vr] share_buttons`, off by default,
Controls tab under Edit controls) makes Edit controls add the pressed button to the control, or take it off (never the
last one), instead of swapping (`frame::Share`; `frame::Assign` when off), the same as Boto VR's Share Buttons. Edit controls (`runtime/src/vr/md3_frame_controls.inl`, button on
the Controls tab under Face buttons) works as in Baiji VR and Azahar VR: the game controller's drawing
(`runtime/src/md3/pad_art.cpp`, ported from Baiji VR's PadArt) with a chip per control naming the Frame buttons (as
printed, under the current Face buttons) that press it; select a chip, press a Steam Frame button within 6 s
(`runtime/include/vr/frame_edit.h`, ported from Baiji VR's PadEdit; the press goes in as its slot), and a control that
had that button swaps with it. A trigger or A on Cancel cancels. The controls guide draws the same game controller with
callouts; the 3D callout band is for other controllers only. The swap switches only show with other VR controllers.

## The desktop window in VR (lane nowin)
On the Frame (`KF_STANDALONE_HEADSET`, `runtime/include/vr/standalone_headset.h`) the game's SDL window is never mapped
while VR runs (`AuroraConfig::desktopWindow`, `AURORA_DESKTOP_WINDOW_HIDDEN`): aurora configures no swapchain for it,
`present_presentation_job` returns at once, and a hidden window does not count as paused (`window::is_paused`). The
presentation snapshots are encoded as before. `aurora_show_desktop_window()` (VR did not start, or the session ended:
`ServiceProducerFrameBoundary`) maps it at the next event pump; the render side then configures the swapchain before
the first present. KARTFRAME_DESKTOP_WINDOW=hidden|clear|shown (the wrapper logs it): clear maps it at opacity 0 (X11),
shown is the old window. Mock check of the Frame path on the desktop: `KARTFRAME_DESKTOP_WINDOW=hidden` in a mock run,
and an Xlib lister (XQueryTree + map state) on the mock's Xvfb display: the window is IsUnMapped until the mock ends
the session, then IsViewable. `mkw_vr_desktop_window_tests` covers the choice.
The VR settings' race pause (`SettingsPauseFlow`, `onboarding_overlay.inl`) presses Start when the panel opens in a race
and again when it closes, only for a pause it made; online (`DWC_GetState` = `func_800D26CC` is not 0) it does nothing.
The log says "VR settings open: pausing the race (Start)" and "VR settings closed: resuming the race (Start)".

## The VR controllers are one GameCube controller (gamepad mode)
In gamepad mode `PAD__Read_HLE` maps the VR controllers over GameCube port 0 (Edit controls: Frame A is GameCube B
by position, the menu button Start). OpenXRInput's virtual SDL gamepad (the Wii Remote mode reads it) is also a port
of its own when another gamepad holds SDL's player slot 0, and launched from Steam that is always so: Steam's Steam
Virtual Gamepad ("Microsoft X-Box 360 pad 0", 28de:11ff, XInput slot 0 in Steam's controller.txt) exists for the
app, so the VR gamepad lands on port 1 with SDL's plain mapping (Frame A is A, no Start). The game takes whichever
port presses A first at the title as player one; Frame A made that port 1 (session 20261203-211353: no port 0
rumble at all, Start and the panel's pause never paused, no pointer in the menus, which only player one's port 0
gets). `vr/vr_pad_ports.h` makes that port no controller. The log has "GameCube ports:" (when they change), each
port's first press and first rumble, the menu controllers the game updates, and "race pause: on/off".
`KARTFRAME_MOCK_STEAM_PAD=1` (mock runs only) attaches a stand-in Steam pad first; the mock check presses Frame A
at the title, walks in with Frame B, then pauses with the menu button and with the panel.

## Crash reports
After a crash the wrapper runs `frame/tools/crash-report.py prepare` into `$KARTFRAME_HOME/crash-report/`; the next VR start
asks (`runtime/src/vr/crash_prompt.inl`) and the wrapper sends on "send". KARTFRAME_SENTRY_TEST_CRASH=1 (session.env) crashes
the game 5 s after start. The DSN: KARTFRAME_SENTRY_DSN or `~/.config/kartframe-dev/sentry-dsn` on this machine (never in the
repo; `frame/release.sh` puts it in the tarball). Symbols: `frame/upload-symbols.sh <kartframe>`. Tests without a network:
`python3 frame/tools/crash-report-test.py`, `frame/test-wrapper-crash-report.sh [dir] [crash file]` (the wrapper flow, to a
stand-in on 127.0.0.1), and the runtime tests `mkw_host_stack_tests [dir]` (writes a real `crash_sigsegv.txt` for the
wrapper test) and `mkw_crash_prompt_tests`. The host stack code is `runtime/include/host_stack_linux.h`. Details: docs/TECHNICAL_NOTES.md, Crash reports.

Report a problem (System > Troubleshooting) makes a masked report of the session in `$KARTFRAME_HOME/problem-report/`
(`runtime/src/problem_report.cpp`, the page `runtime/src/vr/md3_problem_report.inl`); on Send report the wrapper sends it with
`crash-report.py send` and writes `result`. Without kartframe.sh (mockrun.sh, a plain desktop run) there's no Send report.
Tests: `mkw_problem_report_tests` and `frame/test-wrapper-problem-report.sh <build dir>` (scratch HOME, fake DSN on
127.0.0.1). Details: docs/TECHNICAL_NOTES.md, Report a problem.

## App updates and the build record
Every release changes the kit fingerprint, since it hashes every kit file. Before this the wrapper refused a stale
base game (exit 78) and dropped a stale pack to the base game, and `setup.sh` translated and compiled everything
again, because the fingerprint was in the translate keys. A pack took 32 min at -j1.

What really depends on what:
- The translation reads the translator, the disc, `recomp.yml`, `MAP.txt` and `runtime/src` (.cpp/.h/.hpp,
  NativeSourceParsing.cs). The translate keys hash exactly those now, not the fingerprint. The base translation
  is deterministic on the desktop (two runs differ only in output paths), so a rerun writes the same files. A
  pack's translate-mod and emit-build-shards I haven't checked: if they aren't, the shards that differ compile
  again, never a wrong build.
- Translated objects read the headers `mkw_pch.h` pulls in, plus the flags, the compiler and the sysroot. Most
  updates leave those alone (1.0.1 to 1.1.0 changed one, `recomp_mod_loader.h`).
- The link reads the kit's objects and libs, which change every time.

Kit files all carry the tarball's pinned mtime, so ninja alone never saw a header change and kept stale objects.
`kit-build/compiled.record` fixes that: after each build, the sha and mtime of every dependency ninja logged, as
`t` (read by translated code), `r` (the rest) and `w` (translation output). `setup.sh build` checks it first:
- every `t` file unchanged and the same compiler: a relink. Unchanged files get their recorded mtimes back, so
  ninja rebuilds only what really changed. If an `r` file changed, the runtime and product objects and their PCHs
  go too.
- a changed `t` file, another compiler, a new header that could shadow one the translated code read, an unfinished
  build for another kit, or no record: a full build, and the log says which.
- a relink that fails falls back to one full build.

The pieces:
- `setup.sh plan [--profile <id>]` prints current, relink, relink translate (the translation runs first, since
  runtime/src changed, which is most VR updates), full <why> or none, and builds nothing.
- `setup.sh update` brings the base game over. `setup.sh refresh` runs update, then relinks every pack that only
  needs a relink (with or without the translation); `--all` does the full ones too.
- `setup.sh record` writes the missing record of a tree built for the installed kit (trees from 1.1.0 and older).
  install.sh runs it with the old app's kit and toolchain before it copies the new app over, then runs refresh.
  A tree with any object or PCH older than the kit's unpacking (kit.json's ctime) is skipped: an older setup.sh
  could have kept a PCH from the kit before across an update, and ninja would not have seen it.
- New builds install through `bin.next`. If that game is running the build waits there, and `setup.sh commit` (the
  wrapper, at each start) swaps it in. One `setup.sh` per tree (`setup.lock`, flock); a second one exits 3.
- At start the wrapper relinks the chosen pack only when plan says relink. For relink translate or full the base
  game starts instead and `kartframe-mods rebuild <id>` runs as a Mods job at idle priority. A stale base game
  gets `setup.sh update` before it starts (translation included), since nothing else can start.
- `kartframe-mods status` has `stale` per pack: built, but not for this kit (a finished build in bin.next counts).
  The Mods page shows "Needs a rebuild" and a "Rebuild for this version" button.

Updater hook: run the new release's `install.sh`, or `<app>/setup.sh refresh` after anything else that replaces the
app folder. Both are safe while the game runs.

Tests: `frame/test-relink.sh` (host clang, small kits in the release's shape; `KF_MODS_TOOL=<build>/kartframe-mods`
adds the whole update through install.sh, the wrapper and the real helper), `frame/test-installer.sh`,
`mkw_mods_tool_tests`, `mkw_mods_page_tests`. The kit, release and launch helpers are in `frame/test-kit-lib.sh`.

## The built-in updater
`kartframe-mods app-update` (runtime/tools/mods/app_update.{h,cpp}), the game's System tab
(vr/md3_update_rows.inl, the data in vr/mods_page.cpp), the wrapper and install.sh. I copied Boto VR's updater
(BotoVR worktrees/updater, Source/Core/Core/SelfUpdate) where it fits and Azahar VR's where Boto has nothing:
- When: kartframe.sh runs `app-update check --if-due` at each start, in the background, next to the Mods status.
  At most once a day (`update/state.json` keeps when GitHub last answered; a failed check isn't recorded, so the
  next start asks again). On by default, off with `[updates] check = false` (System > Check for updates). Only a
  release install asks: a development install has no `VERSION`. All Boto's.
- What: one unauthenticated GET of `https://api.github.com/repos/simplysanatori/KartFrame/releases/latest`
  (60 an hour per address). Drafts and pre-releases are never offered, and a reply without both flags isn't
  trusted. The tag must be X.Y.Z and newer than `<app>/VERSION`. The asset is picked by its exact name,
  `kartframe-<version>-linux-arm64.tar.gz`, and its address must be this repo's
  `https://github.com/simplysanatori/KartFrame/releases/download/`. A 404 is "no release yet". GitHub's rate limit (403 with
  x-ratelimit-remaining 0, or 429) and no connection go in `check_error`, shown on the update row.
- Verification: the release's `<asset>.sha256` (release.sh writes it) and GitHub's own `digest` for the asset. Both
  must agree when both are there, and one of them must be. Then the size against the API's. After unpacking,
  Boto's whole-release check: install.sh, setup.sh, kartframe.sh, the kit and its helper, and a `VERSION` that
  equals the tag.
- Space: `statvfs` before the download (the tarball, 3x it for the unpacked copy, 256 MB spare), then again once
  the gzip trailer gives the real unpacked size.
- Download: mods_net (https only, its allowlist, which now has api.github.com; every redirect checked). A cut-off
  transfer stays in `.part` and is deleted; the next try starts over (neither sibling resumes either).
- Unpack: mods_tar, my own reader, into `update/stage` (persistent storage, not /tmp, as Azahar). Modes and
  times as GNU tar sets them: setup.sh's relink checks compare file times. `mkw_app_update_tests` checks it against
  GNU tar on a tarball packed the way release.sh packs one.
- Install: the new release's install.sh with `KARTFRAME_SKIP_STEAM=1` (both siblings do this), so the Steam entry
  and its art are never touched. Unlike both siblings it runs while the game runs: install.sh now replaces every
  file and folder by a rename (`put`), never in place, and holds `<app>/.install.lock` while it copies; the
  wrapper waits for that lock. Its `setup.sh refresh` fills 65 to 99 % of the bar
  (`KARTFRAME_PROGRESS_RANGE`, split between the base game and each pack) at the game-running build policy.
- Rollback (mine): `cp -al` of the program folder to `update/app-before` before install.sh runs, and
  `update/installing` names the job until install.sh has the new files in (it removes `KARTFRAME_INSTALL_MARK`
  where it lets go of the lock). An install.sh that fails before that puts the snapshot back. One that was cut
  off then (the job is gone and the marker is still there) is put back by the wrapper at the next start. A
  refresh that doesn't finish is no reason to go back: the wrapper finishes it at the next start.
- Restart: the update row's Restart now exits 75, like the Mods page, and the wrapper starts again from the new
  kartframe.sh. Boto doesn't restart, Azahar's helper relaunches by itself.
- The job runs detached like a Mods job (`StartDetached`), in a systemd user scope when there is one (Boto's
  reason: Steam ending the game must not end the install). The job in the scope rewrites job.json with its own
  pid, and holds `update/job.lock`, so only one runs. Cancel works until install.sh starts.
- Never older: the helper never offers an equal or older version, and install.sh refuses an older release over a
  newer one (`KARTFRAME_ALLOW_OLDER=1` overrides) and exits 0, so FrameDrop's run.sh records its zip and starts the
  newer app.

Other installers: FrameDrop installs into the same `~/Games/KartFrame/app`, so the built-in update just works there.
Its run.sh only reinstalls when its zip's VERSION differs from the one it installed last, which the built-in
update doesn't change. Frametanium Plus (catalog/apps.json) installs KartFrame as an installer app with
`~/Games/KartFrame/app/VERSION` as its versionFile, and its engine reads the installed version from that file
first (Engine::detectInstalled), so it reads the new version back.

Files under `$KARTFRAME_HOME/update/`: state.json, status.toml (the game reads it), job.json, job.log, progress,
error, install.log (install.sh's output), job.lock, and while a job runs download/, stage/, app-before/,
installing.

Test switches: `KARTFRAME_UPDATE_API` (the releases/latest address) with `KARTFRAME_MODS_TEST_ORIGIN` (a loopback
origin mods_net allows), `KARTFRAME_UPDATE_NOW` (the clock for the once-a-day rule), `KARTFRAME_UPDATE_NO_SCOPE=1`
(no systemd scope). The menu's Update and Cancel run `kartframe-mods app-update install` and `cancel`, the same
commands the tests run.

Tests: `mkw_app_update_tests` (versions, the release answer, checksums, space, the state machine, the tar reader),
`mkw_mods_page_tests` (the update row's data), `frame/test-app-update.sh` (end to end: a local stand-in for GitHub,
frame/tools/fake-github.py, toy releases in release.sh's shape, the update while a pack runs, the restart, the base
game and the pack after it, the failures, the rollbacks, an older FrameDrop zip).
