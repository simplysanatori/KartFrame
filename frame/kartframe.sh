#!/bin/bash
# KartFrame launch wrapper, run by the Steam shortcut ("<this script> %command%"). There is no screen
# for messages in VR: everything goes to the session log, and a refusal is a non-zero exit.
#
# Every launch: re-applies SteamVR's per-app settings (it drops them now and then), starts the
# compositor timing logger, runs the game, then writes a session folder
# $KARTFRAME_HOME/sessions/<date-time>/ with launch.log, stdout.log, game.log, vrtiming.log, report.txt.
# $KARTFRAME_HOME/sessions/latest points at the newest one.
#
# Environment (all optional; session.env below is the way to set them from the Steam library):
#   KARTFRAME_HOME          data folder, default ~/.local/share/KartFrame (game/, build/, sessions/)
#   KARTFRAME_REFRESH_HZ    refresh rate, 90 or 120: set as SteamVR's per-app rate and passed to the game (default:
#                           [vr] refresh_rate of UserData/Config.toml, else 90). 90 is the default since session 24:
#                           at 1728 per eye 120 Hz overruns the GPU (SteamVR skipped frames in bursts). 90 Hz shows
#                           the game's 60 frames a second 1.5 refreshes each (interpolated)
#   KARTFRAME_GX_THREAD     1 (default) runs the host side of GX on its own thread (game thread 13.2 -> 8.5 ms a
#                           frame); 0 or off = the old single-thread path
#   KARTFRAME_INTERP_MAX_MS ms of gap across which the interpolation keeps the previous frame (default 33: a missed
#                           retrace glides instead of stepping); 0 or off = the game's own 1.5 intervals
#   KARTFRAME_WORKER_LOCK   narrow (default since session 25) holds the renderer lock only for a refresh set's setup
#                           (Grand Prix 53.9 -> 60.0 fps on the headset); full = the whole set under the lock, as before
#   KARTFRAME_EYE_PX        exact per-eye pixels for this launch, 1024 to 4096. Wins over everything below. Asked of
#                           SteamVR (resolutionOverride) and handed to the game, so both use the same size
#   KARTFRAME_RENDER_SCALE  this launch's [vr] eye_resolution_scale: pixels = 2160 x it (1.0 = the panels' 2160,
#                           0.8 = 1728, SteamVR's Auto here). Used when KARTFRAME_EYE_PX is not set
#                           Neither set: Config.toml [vr] eye_resolution_scale (default 0.8). An older config with
#                           only render_scale (a fraction of 1728) counts as render_scale x 0.8, the same pixels
#   KARTFRAME_FDM_LAYER=0   sets DISABLE_VULKAN_FDM_INJECTION_LAYER=1 (A/B: Valve's FDM layer off)
#   KARTFRAME_FDM_OFFSET    1 lets the game move one density map per eye under the gaze (the GPU's offset extension);
#                           unset or 0: a map per gaze position. Off for now: Turnip reads one density per tile at a
#                           fixed spot of the moved map, and at 1728 per eye that spot is half a tile off the gaze,
#                           so where I look always got 2x2 (mock dump 2026-12-02, frame/DEV.md)
#   KARTFRAME_SYSMEM        1 sets TU_DEBUG=sysmem (measured: the race holds 120 Hz at 1728 only with it), 0 leaves
#                           Turnip in tiled mode. Unset: sysmem, unless KARTFRAME_FOVEATION_PATH=fdm with
#                           [vr] foveated_rendering on (Turnip applies density maps only when it renders in tiles;
#                           the shading rate attachment works in both)
#   KARTFRAME_FOVEATION_PATH vrs: foveate only with the shading rate attachment, fdm: only with density maps;
#                           unset: the attachment (the Frame's Turnip has it)
#   KARTFRAME_PACING        passed through to the game (auto | inline | pipelined)
#   KARTFRAME_END_PHASE     when in the refresh each frame is handed to SteamVR (default "after": just
#                           after the compositor's update, timed from the grid tools/vrtiming.py
#                           publishes; "off" = the wake-up, which doubles the image, see README)
#   KARTFRAME_STEREO_PACKED both eyes of a set in one swapchain (default 1, on: SteamVR then always shows
#                           the two eyes of the same set); 0 or off = one swapchain per eye (A/B, and the
#                           old right-eye double image, see README)
#   KARTFRAME_MENU_CONTROLLERS  eyes (default since session 26: controllers and the pointer ray drawn in front of the
#                           menu screen in 3D, one screen quad per eye; needs the packed swapchain, else off is used);
#                           off = today's old look (they sit behind the screen); projected = the screen drawn into the
#                           room layer (softer text). See frame/perf/LANE_AF.md
#   KARTFRAME_VRTIMING=0    no compositor timing log
#   KARTFRAME_THERMLOG=0    no thermal.tsv (hottest thermal zone, CPU and GPU clocks, CPU load: the game, other
#                           processes, runnable threads; once a second)
#   KARTFRAME_SESSION_ENV_ONCE=1   (inside session.env) delete session.env after this launch
#   KARTFRAME_KEEP_SESSIONS number of session folders kept (default 30)
#   KARTFRAME_SENTRY_TEST_CRASH=1  (test) the game crashes 5 s after start, to try the crash report
# Test hooks: KARTFRAME_VRCMD, KARTFRAME_STEAMVR_DIR, KARTFRAME_VRSETTINGS, KARTFRAME_VRTIMING_PY,
# KARTFRAME_REPORT_PY, KARTFRAME_CRASH_PY, KARTFRAME_EXE.
# The game is given KARTFRAME_CRASH_DIR (a crash report waiting), KARTFRAME_PROBLEM_DIR, KARTFRAME_SESSION_DIR,
# KARTFRAME_APP_DIR and KARTFRAME_PROBLEM_SENDABLE=1 (Report a problem; never the DSN itself).
# Game choice (the Mods page): $KARTFRAME_HOME/mods/selected names an installed pack (mods/<id>/bin/kartframe)
# that starts in place of the base game; "base" or no file starts Mario Kart Wii. A game that exits with
# status 75 asked for a restart (the choice changed): the wrapper starts again, with the new choice.
# After an app update the game, and the chosen pack, are brought to the new kit before they start (see "After an
# app update" below); setup.sh's output for that goes to the session's setup.log.
ORIG_ARGS=("$@")
HERE=$(dirname "$(readlink -f "$0")")
KFHOME=${KARTFRAME_HOME:-$HOME/.local/share/KartFrame}
STAMP=$(date +%Y%m%d-%H%M%S)${KARTFRAME_RESTARTS:+-r$KARTFRAME_RESTARTS}  # a restart gets its own session
SESSION=$KFHOME/sessions/$STAMP
mkdir -p "$SESSION" || exit 1
ln -sfn "$STAMP" "$KFHOME/sessions/latest"
exec > "$SESSION/launch.log" 2>&1
log() { echo "$(date +%T) $*"; }
log "KartFrame wrapper, session $STAMP, steam appid '${SteamAppId:-unset}'"

# An app update (System tab, Update: kartframe-mods runs the new release's install.sh while the game runs).
# install.sh holds .install.lock while it replaces the program's files: wait for it. An update that was cut off
# before its install.sh had the new files in (update/installing names a process that is gone) is undone: the program folder
# goes back to the snapshot the update took first (update/app-before), and that version starts.
if command -v flock > /dev/null && [ -f "$HERE/.install.lock" ]; then
    exec {IL}< "$HERE/.install.lock"
    flock -s -w 600 "$IL" || log "an install still holds $HERE/.install.lock after 10 minutes; starting anyway"
    exec {IL}<&-
fi
if [ -f "$KFHOME/update/installing" ]; then
    read -r UPID < "$KFHOME/update/installing"
    if ! [[ "$UPID" =~ ^[0-9]+$ ]] || [ "$(cat "/proc/$UPID/comm" 2> /dev/null)" != kartframe-mods ]; then
        if [ -d "$KFHOME/update/app-before" ] && [ -f "$KFHOME/update/app-before/kartframe.sh" ] &&
            rm -rf "$KFHOME/update/app-failed" && mv -T "$HERE" "$KFHOME/update/app-failed" && mv -T "$KFHOME/update/app-before" "$HERE"; then
            rm -rf "$KFHOME/update/app-failed" "$KFHOME/update/installing"
            printf '%s\n' "The update stopped before it finished; KartFrame is back to the version it had." > "$KFHOME/update/error"
            log "app update: cut off before install.sh had the new files in; the program folder is back to $(cat "$HERE/VERSION" 2> /dev/null)"
            export KARTFRAME_RESTARTS=$(( ${KARTFRAME_RESTARTS:-0} + 1 ))   # a session of its own
            exec bash "$HERE/kartframe.sh" "${ORIG_ARGS[@]}"
        fi
        rm -f "$KFHOME/update/installing"
        log "app update: cut off before install.sh had the new files in, and there is no snapshot to go back to"
    fi
fi

# One launch's test environment: VAR=value lines (KARTFRAME_*, DISABLE_VULKAN_FDM_INJECTION_LAYER, ...).
# A queue of one-launch test settings (KFHOME/session.queue/*.env, taken in name order): when no
# session.env is waiting, the next queued file becomes this launch's session.env.
if [ ! -f "$KFHOME/session.env" ] && [ -d "$KFHOME/session.queue" ]; then
    NEXT=$(ls "$KFHOME/session.queue"/*.env 2> /dev/null | head -1)
    [ -n "$NEXT" ] && { mv "$NEXT" "$KFHOME/session.env"; log "session.queue: using $(basename "$NEXT")"; }
fi
if [ -f "$KFHOME/session.env" ]; then
    log "session.env:"; cat "$KFHOME/session.env"; cp "$KFHOME/session.env" "$SESSION/session.env"
    set -a; . "$KFHOME/session.env"; set +a
    [ "$KARTFRAME_SESSION_ENV_ONCE" = 1 ] && { rm -f "$KFHOME/session.env"; log "session.env deleted (KARTFRAME_SESSION_ENV_ONCE)"; }
fi
[ "$KARTFRAME_SENTRY_TEST_CRASH" = 1 ] && { export KARTFRAME_SENTRY_TEST_CRASH; log "KARTFRAME_SENTRY_TEST_CRASH=1: the game crashes 5 s after start (test)"; }
[ "$KARTFRAME_FDM_LAYER" = 0 ] && { export DISABLE_VULKAN_FDM_INJECTION_LAYER=1; log "A/B: Valve FDM layer disabled"; }
export KARTFRAME_FDM_OFFSET=${KARTFRAME_FDM_OFFSET:-0}; [ "$KARTFRAME_FDM_OFFSET" = 0 ] || log "KARTFRAME_FDM_OFFSET=$KARTFRAME_FDM_OFFSET: moved density maps"
[ -n "$KARTFRAME_PACING" ] && { export KARTFRAME_PACING; log "KARTFRAME_PACING=$KARTFRAME_PACING"; }
# The game's desktop window in VR: hidden (default here, never shown and nothing presented to it), clear (mapped
# see-through, Azahar VR's way) or shown (as before: gamescope shows it in the headset over the game).
[ -n "$KARTFRAME_DESKTOP_WINDOW" ] && { export KARTFRAME_DESKTOP_WINDOW; log "KARTFRAME_DESKTOP_WINDOW=$KARTFRAME_DESKTOP_WINDOW"; }
EP=${KARTFRAME_END_PHASE:-after}
if [ "$EP" = off ] || [ "$EP" = 0 ]; then unset KARTFRAME_END_PHASE; log "KARTFRAME_END_PHASE=off: frames handed over at the wake-up"; else export KARTFRAME_END_PHASE=$EP; log "KARTFRAME_END_PHASE=$EP"; fi
SP=${KARTFRAME_STEREO_PACKED:-1}
if [ "$SP" = off ] || [ "$SP" = 0 ]; then export KARTFRAME_STEREO_PACKED=0; log "KARTFRAME_STEREO_PACKED=0: one swapchain per eye"; else export KARTFRAME_STEREO_PACKED=1; log "KARTFRAME_STEREO_PACKED=1: both eyes of a set in one swapchain"; fi
# Menu controllers (the game reads eyes|projected, anything else is off): eyes unless off or projected. Eyes needs the packed swapchain.
MC=${KARTFRAME_MENU_CONTROLLERS:-eyes}
case "$MC" in
    off | 0) export KARTFRAME_MENU_CONTROLLERS=off; log "KARTFRAME_MENU_CONTROLLERS=off: controllers and the ray hidden behind the menu screen" ;;
    projected) export KARTFRAME_MENU_CONTROLLERS=projected; log "KARTFRAME_MENU_CONTROLLERS=projected: menu screen drawn into the room layer" ;;
    *)
        [ "$MC" = eyes ] || log "KARTFRAME_MENU_CONTROLLERS=$MC is not off, eyes or projected, using eyes"
        if [ "$KARTFRAME_STEREO_PACKED" = 1 ]; then export KARTFRAME_MENU_CONTROLLERS=eyes; log "KARTFRAME_MENU_CONTROLLERS=eyes: controllers and the ray in front of the menu screen (off or projected to compare)"
        else export KARTFRAME_MENU_CONTROLLERS=off; log "KARTFRAME_MENU_CONTROLLERS=eyes needs KARTFRAME_STEREO_PACKED=1, using off"; fi ;;
esac

# GX thread (the game reads KARTFRAME_GX_THREAD=0|1 only, anything else it ignores): on unless 0 or off.
GXT=${KARTFRAME_GX_THREAD:-1}
if [ "$GXT" = off ] || [ "$GXT" = 0 ]; then export KARTFRAME_GX_THREAD=0; log "KARTFRAME_GX_THREAD=0: GX on the game thread"; else export KARTFRAME_GX_THREAD=1; log "KARTFRAME_GX_THREAD=1: GX thread on (0 turns it off)"; fi
# Interpolation window: 33 ms unless set (a number of ms) or 0 / off. Read by the renderer, 1 to 100 ms.
IM=${KARTFRAME_INTERP_MAX_MS:-33}
if [ "$IM" = off ] || [ "$IM" = 0 ]; then unset KARTFRAME_INTERP_MAX_MS; log "KARTFRAME_INTERP_MAX_MS=off: previous frame kept across 1.5 intervals only"
elif [[ "$IM" =~ ^[0-9]+(\.[0-9]+)?$ ]]; then export KARTFRAME_INTERP_MAX_MS=$IM; log "KARTFRAME_INTERP_MAX_MS=$IM (0 turns it off)"
else log "KARTFRAME_INTERP_MAX_MS=$IM is not a number of ms, using 33"; export KARTFRAME_INTERP_MAX_MS=33; fi
# Frame worker lock (the game reads KARTFRAME_WORKER_LOCK=narrow only; anything else is the full lock): narrow unless full.
WL=${KARTFRAME_WORKER_LOCK:-narrow}
if [ "$WL" = full ]; then export KARTFRAME_WORKER_LOCK=full; log "KARTFRAME_WORKER_LOCK=full: refresh sets hold the renderer lock throughout"
else [ "$WL" = narrow ] || log "KARTFRAME_WORKER_LOCK=$WL is not narrow or full, using narrow"; export KARTFRAME_WORKER_LOCK=narrow; log "KARTFRAME_WORKER_LOCK=narrow (full holds the lock for the whole set)"; fi

# CPU cores (lane cores). SteamOS on the Steam Frame starts the Steam session on cores 0-4 (user.conf
# CPUAffinity=0,1,2,3,4: the two A520s and three A720s, not the four faster ones: A720 x2, X4) and a game
# started from Steam inherits that. KARTFRAME_CORES widens this wrapper's own mask before anything starts
# (the game, the timing logger and the thermal sampler below all inherit it): all = every core (default),
# a list like 2-7 or 0-6, or keep = the mask the wrapper was started with. KARTFRAME_ALL_CORES=0 is keep.
# A mask the machine refuses is logged and the old one kept.
CORES=${KARTFRAME_CORES:-all}
[ "$KARTFRAME_ALL_CORES" = 0 ] && CORES=keep
MASK_WAS=; while read -r k v; do [ "$k" = Cpus_allowed_list: ] && MASK_WAS=$v; done < /proc/self/status
NCPU=$(nproc --all 2> /dev/null || echo 1)
case "$CORES" in
    keep | off | 0) log "CPU cores: kept as started ($MASK_WAS; KARTFRAME_CORES=all widens to 0-$((NCPU - 1)))" ;;
    *)
        [ "$CORES" = all ] && CORES=0-$((NCPU - 1))
        if ! [[ "$CORES" =~ ^[0-9]+(-[0-9]+)?(,[0-9]+(-[0-9]+)?)*$ ]]; then
            log "KARTFRAME_CORES=$CORES is not all, keep or a CPU list like 2-7; kept $MASK_WAS"
        elif [ "$CORES" = "$MASK_WAS" ]; then log "CPU cores: $MASK_WAS (already)"
        elif command -v taskset > /dev/null && taskset -pc "$CORES" $$ > /dev/null 2>&1; then
            MASK_NOW=; while read -r k v; do [ "$k" = Cpus_allowed_list: ] && MASK_NOW=$v; done < /proc/self/status
            log "CPU cores: $MASK_NOW (started on $MASK_WAS; KARTFRAME_ALL_CORES=0 keeps that)"
        else log "CPU cores: could not set $CORES, kept $MASK_WAS"; fi ;;
esac

# The game: Steam's %command% (the binary the shortcut names), else the installed one. Steam now puts
# its own launchers in front of it (steam-launch-wrapper ... -- reaper SteamLaunch AppId=... -- <game>),
# so the game is the first executable argument named kartframe, and only what follows it goes to the game.
log "steam command: $*"
EXE=
i=0
for a in "$@"; do
    i=$((i + 1))
    case $a in */kartframe) if [ -x "$a" ]; then EXE=$a; shift $i; break; fi ;; esac
done
if [ -n "$EXE" ]; then
    EXE=${KARTFRAME_EXE:-$EXE}
else
    EXE=${KARTFRAME_EXE:-${1:-$KFHOME/bin/kartframe}}
    [ $# -gt 0 ] && shift
fi
# setup.sh of this install (a release's app folder has it; a development install has neither it nor a kit). It
# runs without the Steam runtime's library paths, its output in the session's setup.log.
SETUP=$HERE/setup.sh
setup() { env -u LD_LIBRARY_PATH -u LD_PRELOAD KARTFRAME_HOME="$KFHOME" bash "$SETUP" "$@" >> "$SESSION/setup.log" 2>&1; }
# A build that finished while its game ran waits in bin.next: it takes over now, before anything starts.
if [ -f "$SETUP" ] && [ -f "$KFHOME/bin.next/kartframe.build.txt" ]; then
    setup commit; log "a new build of the base game was waiting: $([ -e "$KFHOME/bin.next" ] && echo "still waiting (setup.log)" || echo "now in bin")"
fi
# The base binary (Steam's shortcut names it) gives way to the pack chosen on the Mods page.
BASE_EXE=$KFHOME/bin/kartframe
if [ -z "${KARTFRAME_EXE:-}" ] && [ "$(readlink -f "$EXE" 2> /dev/null)" = "$(readlink -f "$BASE_EXE" 2> /dev/null)" ]; then
    CHOICE=$(head -n1 "$KFHOME/mods/selected" 2> /dev/null | tr -cd 'a-z0-9-')
    if [ -n "$CHOICE" ] && [ "$CHOICE" != base ]; then
        if [ -f "$SETUP" ] && [ -f "$KFHOME/mods/$CHOICE/bin.next/kartframe.build.txt" ]; then
            setup commit --profile "$CHOICE"
            log "a new build of $CHOICE was waiting: $([ -e "$KFHOME/mods/$CHOICE/bin.next" ] && echo "still waiting (setup.log)" || echo "now in bin")"
        fi
        if [ -x "$KFHOME/mods/$CHOICE/bin/kartframe" ]; then EXE=$KFHOME/mods/$CHOICE/bin/kartframe; log "game choice: $CHOICE ($EXE)"
        else log "game choice $CHOICE is not installed; starting the base game"; CHOICE=; fi
    else
        CHOICE=
    fi
fi
[ -x "$EXE" ] || { log "REFUSING TO START: no game binary at $EXE (run frame/setup.sh)"; exit 1; }

# Kit check: the installed binary must have been built against the kit that is installed now.
# Installed kit: <app>/kit/kit.json "fingerprint"; the built game's record: $KFHOME/bin/kartframe.fingerprint.
# kit_fingerprint FILE prints the "fingerprint" of a kit.json, or the first line of a plain file.
kit_fingerprint() {
    python3 -I -c '
import json, sys
t = open(sys.argv[1]).read()
try:
    print(json.loads(t)["fingerprint"])
except Exception:
    print(t.split("\n")[0].strip())' "$1" 2> /dev/null
}
kit_check() {  # prints the reason and returns 1 when the binary and the kit disagree
    local kit= built=
    [ -f "$HERE/kit/kit.json" ] && kit=$HERE/kit/kit.json
    [ -f "$(dirname "$EXE")/kartframe.fingerprint" ] && built=$(dirname "$EXE")/kartframe.fingerprint
    [ -n "$kit" ] || { log "kit check: no kit fingerprint installed (development build), skipped"; return 0; }
    [ -n "$built" ] || { echo "no record of the kit this binary was built against; run frame/setup.sh again"; return 1; }
    local k b
    k=$(kit_fingerprint "$kit"); b=$(kit_fingerprint "$built")
    [ -n "$k" ] && [ "$k" = "$b" ] && { log "kit check: ok (${k:0:12})"; return 0; }
    echo "the game was built for another kit (${b:0:12} vs installed ${k:0:12}); run frame/setup.sh again"; return 1
}
# After an app update (a new kit) the game is brought to it here, before it starts (install.sh's
# setup.sh refresh has usually done it already). setup.sh plan says what that costs:
#   relink: the translated code is kept and only the link and a few files run; done now for the chosen pack.
#   relink translate, full: the translation runs again first, or everything is compiled again. The base game
#           is brought over now anyway (nothing else can start). A pack gives way to the base game, and its
#           rebuild runs as a Mods page job (progress on its row) while I play; the next start after it has
#           finished starts the pack.
# setup.sh exits 3 while another setup.sh (install.sh's refresh, a Mods job) works on the same tree.
REBUILD=
if [ -n "${CHOICE:-}" ] && [ "$EXE" = "$KFHOME/mods/$CHOICE/bin/kartframe" ] && ! why=$(kit_check); then
    PLAN=; [ -f "$SETUP" ] && PLAN=$(env -u LD_LIBRARY_PATH -u LD_PRELOAD KARTFRAME_HOME="$KFHOME" bash "$SETUP" plan --profile "$CHOICE" 2>> "$SESSION/setup.log")
    log "game choice $CHOICE: $why; setup.sh plan: ${PLAN:-none (no setup.sh)}"
    if [ "$PLAN" = relink ]; then
        log "relinking $CHOICE for this kit (setup.log)"
        if setup --profile "$CHOICE" && why=$(kit_check); then log "relinked $CHOICE"
        else log "the relink of $CHOICE did not finish (setup.log)"; fi
    fi
    if ! why=$(kit_check); then
        log "game choice $CHOICE: $why; starting the base game, its rebuild runs on the Mods page"
        [ -f "$KFHOME/mods/$CHOICE/error" ] && log "(not started again: its last job failed; Rebuild for this version on the Mods page retries)" || REBUILD=$CHOICE
        EXE=$BASE_EXE
    fi
fi
if ! why=$(kit_check) && [ -f "$SETUP" ] && [ -f "$HERE/kit/kit.json" ]; then
    log "base game: $why; updating it for this kit (setup.sh update, setup.log)"
    setup update; rc=$?
    if [ "$rc" = 3 ] && command -v flock > /dev/null; then
        log "another setup.sh is working on the base game; waiting for it"
        flock "$KFHOME/build/setup.lock" true; setup update
    fi
    why=$(kit_check) && log "base game updated for this kit"
fi
if ! why=$(kit_check); then log "REFUSING TO START: $why"; exit 78; fi
[ -n "$why" ] && echo "$why"

# The Mods page: the game reads $KARTFRAME_HOME/mods/status.toml and runs the kit's kartframe-mods for
# installs (a development install has it in bin/). The status (with this run's one catalogue fetch) is
# refreshed in the background, never holding up the start. The helper needs only the system's libraries,
# so it runs without the Steam runtime's library paths (the game starts it the same way).
export KARTFRAME_HOME=$KFHOME KARTFRAME_APP=$HERE
for t in "$HERE/kit/bin/kartframe-mods" "$KFHOME/bin/kartframe-mods"; do
    [ -x "$t" ] || continue
    export KARTFRAME_MODS_TOOL=$t
    (env -u LD_LIBRARY_PATH -u LD_PRELOAD "$t" status --write > /dev/null 2>&1 &)
    # The app update check: at most once a day, a release install only (it has a VERSION), and not with System >
    # Check for updates off ([updates] check = false in Config.toml). It asks GitHub for the latest release only.
    UPDATES=$(awk -F= '/^[ \t]*\[/ { u = ($0 ~ /^[ \t]*\[updates\][ \t]*$/) } u && $1 ~ /^[ \t]*check[ \t]*$/ {
        v = $2; sub(/#.*/, "", v); gsub(/[ \t"]/, "", v); print v; exit }' "$KFHOME/UserData/Config.toml" 2> /dev/null)
    if [ -f "$HERE/VERSION" ] && [ "$UPDATES" != false ]; then
        (env -u LD_LIBRARY_PATH -u LD_PRELOAD "$t" app-update check --if-due > /dev/null 2>&1 &)
    else
        (env -u LD_LIBRARY_PATH -u LD_PRELOAD "$t" app-update status --write > /dev/null 2>&1 &)
    fi
    # The chosen pack that needs a full build for this kit: its rebuild, as a detached job with the game's build
    # policy (idle priority, off the game's core), since the game starts now.
    if [ -n "$REBUILD" ]; then
        env -u LD_LIBRARY_PATH -u LD_PRELOAD KARTFRAME_MODS_GAME_RUNNING=1 "$t" rebuild "$REBUILD" > /dev/null 2>&1
        log "rebuild of $REBUILD for this kit started (Mods page; exit $?)"
    fi
    break
done

# Portable mode: portable.txt in KFHOME (a parent of bin/) makes the game's root $KFHOME/UserData.
STATE=$KFHOME/UserData
mkdir -p "$STATE"; [ -f "$KFHOME/portable.txt" ] || : > "$KFHOME/portable.txt"
if [ ! -f "$STATE/Config.toml" ] && [ -f "$HERE/Config.frame.toml" ]; then
    sed "s|@DVD_ROOT@|$KFHOME/game/DATA|" "$HERE/Config.frame.toml" > "$STATE/Config.toml" &&
        log "seeded $STATE/Config.toml"
fi

# TU_DEBUG=sysmem: Turnip then renders every pass straight to memory. Fragment density maps work only in
# tiled (GMEM) rendering (tu_cmd_render_sysmem never looks at them); the shading rate attachment, the
# game's foveation on the Frame, works in both (GPU test on the Frame, 2026-12-02), and sysmem was the faster
# mode for this game (TECHNICAL_NOTES). So sysmem unless density maps were asked for
# (KARTFRAME_FOVEATION_PATH=fdm) with foveation on, or KARTFRAME_SYSMEM says otherwise.
FOVEATION=$(awk -F= '/^[ \t]*\[/ { vr = ($0 ~ /^[ \t]*\[vr\][ \t]*$/) } vr && $1 ~ /^[ \t]*foveated_rendering[ \t]*$/ {
    v = $2; sub(/#.*/, "", v); gsub(/[ \t"]/, "", v); print v; exit }' "$STATE/Config.toml" 2> /dev/null)
case "${KARTFRAME_SYSMEM:-}" in
    1) export TU_DEBUG=sysmem; log "TU_DEBUG=sysmem (KARTFRAME_SYSMEM=1)" ;;
    0) log "TU_DEBUG=sysmem not set (KARTFRAME_SYSMEM=0)" ;;
    *) if [ "${KARTFRAME_FOVEATION_PATH:-}" != fdm ] || [ "${FOVEATION:-low}" = off ]; then export TU_DEBUG=sysmem; log "TU_DEBUG=sysmem (foveation ${FOVEATION:-low (default)} through the shading rate attachment, which works in sysmem; KARTFRAME_SYSMEM=0 turns it off)"
       else log "TU_DEBUG=sysmem not set: KARTFRAME_FOVEATION_PATH=fdm with [vr] foveated_rendering ${FOVEATION:-low (default)}, and Turnip applies density maps only in tiled rendering (KARTFRAME_SYSMEM=1 forces sysmem)"; fi ;;
esac

# SteamVR's per-app settings, every launch. SteamAppId is set by Steam for a library launch.
# The refresh rate: KARTFRAME_REFRESH_HZ, else the config's [vr] refresh_rate, else 90. SteamVR offers the game
# only the rate its per-app setting runs, so the wrapper sets that rate and hands the same one to the game.
HZ_FROM=KARTFRAME_REFRESH_HZ HZ=$KARTFRAME_REFRESH_HZ
if [ -z "$HZ" ]; then
    HZ_FROM="Config.toml [vr] refresh_rate"
    HZ=$(awk -F= '/^[ \t]*\[/ { vr = ($0 ~ /^[ \t]*\[vr\][ \t]*$/) } vr && $1 ~ /^[ \t]*refresh_rate[ \t]*$/ {
        v = $2; sub(/#.*/, "", v); gsub(/[ \t"]/, "", v); print v; exit }' "$STATE/Config.toml" 2> /dev/null)
    [ -n "$HZ" ] || { HZ_FROM=default; HZ=90; }
fi
case "$HZ" in 90 | 90.0 | 120 | 120.0) HZ=${HZ%.0} ;; *) log "refresh rate $HZ ($HZ_FROM) is not 90 or 120, using 90"; HZ=90 HZ_FROM=default ;; esac
export KARTFRAME_REFRESH_HZ=$HZ
log "refresh rate $HZ Hz ($HZ_FROM)"
# The per-eye size, in pixels: the panels' 2160 x [vr] eye_resolution_scale (default 0.8 = 1728, SteamVR's Auto on the
# Frame). The wrapper asks SteamVR for exactly that (resolutionOverride) and hands it to the game as KARTFRAME_EYE_PX,
# so the game renders what SteamVR was asked for and nothing scales twice. Pixels are even, 1024 to 4096.
eye_px() { awk -v s="$1" 'BEGIN { p = int(s * 2160 / 2 + 0.5) * 2; if (p < 1024) p = 1024; if (p > 4096) p = 4096; print p }'; }
cfg_vr() { awk -F= -v key="$1" '/^[ \t]*\[/ { vr = ($0 ~ /^[ \t]*\[vr\][ \t]*$/) } vr && $1 ~ ("^[ \t]*" key "[ \t]*$") {
    v = $2; sub(/#.*/, "", v); gsub(/[ \t"]/, "", v); print v; exit }' "$STATE/Config.toml" 2> /dev/null; }
is_num() { [[ "$1" =~ ^[0-9]*\.?[0-9]+$ ]] && awk -v s="$1" 'BEGIN { exit !(s > 0) }'; }
EYE_PX= EYE_FROM=
if [ -n "$KARTFRAME_EYE_PX" ]; then
    if [[ "$KARTFRAME_EYE_PX" =~ ^[0-9]+$ ]] && [ "$KARTFRAME_EYE_PX" -ge 1024 ] && [ "$KARTFRAME_EYE_PX" -le 4096 ]; then
        EYE_PX=$KARTFRAME_EYE_PX EYE_FROM=KARTFRAME_EYE_PX
    else
        log "KARTFRAME_EYE_PX=$KARTFRAME_EYE_PX is not a size from 1024 to 4096, ignored"
    fi
fi
if [ -z "$EYE_PX" ] && [ -n "$KARTFRAME_RENDER_SCALE" ]; then
    if is_num "$KARTFRAME_RENDER_SCALE"; then
        EYE_PX=$(eye_px "$KARTFRAME_RENDER_SCALE") EYE_FROM="KARTFRAME_RENDER_SCALE=$KARTFRAME_RENDER_SCALE"
    else
        log "KARTFRAME_RENDER_SCALE=$KARTFRAME_RENDER_SCALE is not a number, ignored"
    fi
fi
if [ -z "$EYE_PX" ]; then
    EYE_SCALE=$(cfg_vr eye_resolution_scale); EYE_FROM="Config.toml eye_resolution_scale $EYE_SCALE"
    if ! is_num "$EYE_SCALE"; then
        OLD_SCALE=$(cfg_vr render_scale)
        if is_num "$OLD_SCALE"; then
            EYE_SCALE=$(awk -v s="$OLD_SCALE" 'BEGIN { printf "%.4f", s * 0.8 }') EYE_FROM="Config.toml render_scale $OLD_SCALE (old key, x 0.8)"
        else
            EYE_SCALE=0.8 EYE_FROM=default
        fi
    fi
    EYE_PX=$(eye_px "$EYE_SCALE")
fi
export KARTFRAME_EYE_PX=$EYE_PX
log "eye size $EYE_PX per eye ($EYE_FROM): asked of SteamVR and handed to the game (SteamVR: Auto 1728, 100 % 2160)"
VRCMD=${KARTFRAME_VRCMD:-$(command -v vrcmd || echo /opt/steamvr/bin/linuxarm64/vrcmd)}
VRSETTINGS=${KARTFRAME_VRSETTINGS:-$HOME/.config/openvr/config/steamvr.vrsettings}
STEAMVR_DIR=${KARTFRAME_STEAMVR_DIR:-/opt/steamvr/bin/linuxarm64}
SETTINGS="preferredRefreshRate=$HZ framesToThrottle=0 additionalFramesToPredict=0 motionSmoothingOverride=2 resolutionOverride=$EYE_PX"
if [ -z "$SteamAppId" ]; then
    log "no SteamAppId: SteamVR per-app settings NOT applied (not a Steam library launch)"
elif [ ! -x "$VRCMD" ]; then
    log "no vrcmd at $VRCMD: SteamVR per-app settings NOT applied"
else
    for kv in $SETTINGS; do
        "$VRCMD" --set-settings-int "steam.app.$SteamAppId.${kv%=*}" "${kv#*=}" > /dev/null 2>&1 ||
            log "WARNING: vrcmd could not set ${kv%=*} (is SteamVR running?)"
    done
    sleep 0.3   # SteamVR writes its settings file shortly after a change
    # Read back from SteamVR's settings file and log every difference.
    python3 -I - "$VRSETTINGS" "steam.app.$SteamAppId" $SETTINGS << 'PY' || log "settings read-back failed"
import json, sys, time
path, section, pairs = sys.argv[1], sys.argv[2], sys.argv[3:]
try:
    got = json.load(open(path)).get(section, {})
except (OSError, ValueError) as e:
    print(f"{time.strftime('%T')} read-back: cannot read {path} ({e.__class__.__name__}); settings unverified")
    sys.exit(0)
bad = 0
for p in pairs:
    k, v = p.split("=")
    if str(got.get(k)) != v:
        bad += 1
        print(f"{time.strftime('%T')} MISMATCH {section}.{k}: wanted {v}, SteamVR has {got.get(k)}")
print(f"{time.strftime('%T')} read-back: {len(pairs) - bad} of {len(pairs)} per-app settings as asked")
PY
fi

# Compositor timing for the whole session; it cannot stop the game from starting.
VRT_PID=
VRT=${KARTFRAME_VRTIMING_PY:-$HERE/tools/vrtiming.py}
if [ "${KARTFRAME_VRTIMING:-1}" != 0 ] && [ -f "$VRT" ] && [ -f "$STEAMVR_DIR/libopenvr_api.so" ]; then
    env -u LD_LIBRARY_PATH python3 -I "$VRT" 86400 "$SESSION/vrtiming.log" > /dev/null 2>&1 &
    VRT_PID=$!
else
    log "no vrtiming.log (disabled, or vrtiming.py / libopenvr_api.so missing)"
fi

# Other work on the game's CPUs (lane AO): session 26 stuttered every few seconds because two container
# builds compiled on the same CPUs through the whole launch (the game's threads waited 10-12 ms for a CPU
# in each slow frame; 0.2-0.7 ms in session 25). Compilers running now are named here; thermal.tsv
# below has the CPU load per second, and the report's last lines sum it up.
BUILDS=$(pgrep -x 'cc1|cc1plus|cc1obj|lto1|collect2|ld|ld.lld|ld.gold|clang|clang\+\+|rustc|ninja|make|cmake' -l 2> /dev/null \
    | awk '{n[$2]++} END {for (k in n) printf "%s%s x%d", (s++ ? ", " : ""), k, n[k]}')
[ -n "$BUILDS" ] && log "WARNING: build processes running now ($BUILDS): they share the game's CPUs; expect stutter until they finish"

# Heat and clocks once a second (lane AJ): thermal.tsv = time, hottest zone (C) and its type, each CPU's
# current clock (MHz, cpu0..), the GPU clock (MHz); then (lane AO) the load on the CPUs this wrapper may
# use (its affinity, e.g. 3-7): busy CPUs, of them the game (process "kartframe", found once it runs),
# the rest = other processes, and the machine's runnable threads (procs_running). Shell builtins only.
THERM_PID=
if [ "${KARTFRAME_THERMLOG:-1}" != 0 ]; then
    (
        allowed=; while read -r k v; do [ "$k" = Cpus_allowed_list: ] && allowed=$v; done < /proc/self/status
        declare -A mine=(); IFS=, read -r -a parts <<< "${allowed:-0-1023}"
        for r in "${parts[@]}"; do a=${r%-*}; b=${r#*-}; for ((c = a; c <= b && c < 1024; c++)); do mine[cpu$c]=1; done; done
        nmine=0; while read -r k _; do [ -n "${mine[$k]}" ] && nmine=$((nmine + 1)); done < /proc/stat
        cpus100() { [ "$2" -gt 0 ] || { echo 0.00; return; }; local v=$(($1 * nmine * 100 / $2)); printf '%d.%02d' $((v / 100)) $((v % 100)); }
        pbusy=; ptot=; pgame=; kfpid=
        zones=(/sys/class/thermal/thermal_zone*); types=()
        for z in "${zones[@]}"; do t=?; read -r t < "$z/type" 2> /dev/null; types+=("$t"); done
        cpus=(/sys/devices/system/cpu/cpu[0-9]*/cpufreq/scaling_cur_freq)
        gpu=$(ls -d /sys/class/devfreq/*.gpu 2> /dev/null | head -1)
        echo "# time hot_C zone_type MHz:${cpus[*]//[!0-9 ]/} gpu_MHz busy_cpus(of $nmine: ${allowed:-all}) game_cpus other_cpus runnable"
        while :; do
            hot=-999999; ht=?; i=0
            for z in "${zones[@]}"; do v=; read -r v < "$z/temp" 2> /dev/null
                [ -n "$v" ] && [ "$v" -gt "$hot" ] 2> /dev/null && { hot=$v; ht=${types[$i]}; }; i=$((i + 1)); done
            line="$EPOCHREALTIME $((hot / 1000)).$(((hot % 1000) / 100)) $ht"
            for c in "${cpus[@]}"; do v=0; read -r v < "$c" 2> /dev/null; line+=" $((v / 1000))"; done
            v=0; [ -n "$gpu" ] && read -r v < "$gpu/cur_freq" 2> /dev/null; line+=" $((v / 1000000))"
            busy=0; tot=0; run=0
            while read -r k u n sy idle io irq sirq st _; do
                if [ -n "${mine[$k]}" ]; then b=$((u + n + sy + irq + sirq + st)); busy=$((busy + b)); tot=$((tot + b + idle + io))
                elif [ "$k" = procs_running ]; then run=$u; fi
            done < /proc/stat
            if [ -z "$kfpid" ]; then
                for d in /proc/[0-9]*; do c=; read -r c < "$d/comm" 2> /dev/null; [ "$c" = kartframe ] && kfpid=${d#/proc/}; done
            fi
            game=0; if [ -n "$kfpid" ] && read -r ps < "/proc/$kfpid/stat" 2> /dev/null; then
                ps=${ps##*) }; f=($ps); game=$((f[11] + f[12])); fi
            if [ -n "$ptot" ]; then dt=$((tot - ptot)); db=$((busy - pbusy)); dg=$((game - pgame)); [ "$dg" -lt 0 ] && dg=0
                oth=$((db - dg)); [ "$oth" -lt 0 ] && oth=0
                line+=" $(cpus100 "$db" "$dt") $(cpus100 "$dg" "$dt") $(cpus100 "$oth" "$dt") $run"
            else line+=" - - - $run"; fi
            pbusy=$busy; ptot=$tot; pgame=$game
            echo "$line"; sleep 1
        done
    ) > "$SESSION/thermal.tsv" 2> /dev/null &
    THERM_PID=$!
fi

# Crash reports (tools/crash-report.py). After a run that crashed, the report is prepared in
# $KFHOME/crash-report (below, after the game). At the next start the game asks whether to send it and
# writes the answer there: "send" sends that one report to Sentry, "dont" deletes it. Nothing is sent
# without that answer. A send that fails keeps the report, and the game asks again next time.
CRASH_PY=${KARTFRAME_CRASH_PY:-$HERE/tools/crash-report.py}
CRASH_DIR=$KFHOME/crash-report
crash_answer() {
    [ -f "$CRASH_DIR/answer" ] || return 0
    if [ "$(head -n 1 "$CRASH_DIR/answer")" = send ]; then
        if python3 -I "$CRASH_PY" send "$CRASH_DIR" --app "$HERE"; then rm -rf "$CRASH_DIR"
        else rm -f "$CRASH_DIR/answer"; log "crash report: kept, the game asks again next time"; fi
    else
        rm -rf "$CRASH_DIR"; log "crash report: not sent (Don't Send), deleted"
    fi
}
CRASH_WATCH_PID=
if [ -f "$CRASH_PY" ]; then
    crash_answer
    [ -f "$CRASH_DIR/whats-sent.txt" ] && { export KARTFRAME_CRASH_DIR=$CRASH_DIR; log "crash report from an earlier run waiting: the game asks whether to send it"; }
fi

# Report a problem (runtime/include/problem_report.h). The game makes a report of this session in
# $KFHOME/problem-report when the player asks for one, and writes "send" into its answer only on Send
# report. The watcher below then sends that one report with crash-report.py send (the DSN stays here;
# the game is only told whether there is one) and writes result: "sent <event id>", or "failed" with
# the report kept for another try. An answer left by a run that ended mid-send is not sent now: it
# becomes "failed", and the game offers the report again.
PROBLEM_DIR=$KFHOME/problem-report
problem_send() {
    mv -f "$PROBLEM_DIR/answer" "$PROBLEM_DIR/sending" 2> /dev/null || return 0
    local out id
    if [ "$(head -n 1 "$PROBLEM_DIR/sending")" = send ] && out=$(python3 -I "$CRASH_PY" send "$PROBLEM_DIR" --app "$HERE" 2>&1); then
        echo "$out"
        id=$(printf '%s\n' "$out" | sed -n 's/^crash report sent: event \([0-9a-f]*\).*/\1/p' | head -n 1)
        find "$PROBLEM_DIR" -mindepth 1 -delete
        echo "sent $id" > "$PROBLEM_DIR/result.tmp"; log "problem report: sent"
    else
        echo "$out"
        rm -f "$PROBLEM_DIR/sending"; echo failed > "$PROBLEM_DIR/result.tmp"; log "problem report: not sent, kept for another try"
    fi
    rm -f "$PROBLEM_DIR/sending"; mv -f "$PROBLEM_DIR/result.tmp" "$PROBLEM_DIR/result"
}
PROBLEM_WATCH_PID=
if [ -f "$CRASH_PY" ]; then
    if [ -f "$PROBLEM_DIR/answer" ] || [ -f "$PROBLEM_DIR/sending" ]; then
        rm -f "$PROBLEM_DIR/answer" "$PROBLEM_DIR/sending"; echo failed > "$PROBLEM_DIR/result"
        log "problem report: an earlier send did not finish; kept, not sent now"
    fi
    export KARTFRAME_PROBLEM_DIR=$PROBLEM_DIR KARTFRAME_SESSION_DIR=$SESSION KARTFRAME_APP_DIR=$HERE
    if python3 -I "$CRASH_PY" can-send --app "$HERE" > /dev/null 2>&1; then
        export KARTFRAME_PROBLEM_SENDABLE=1; log "problem report: Send report offered"
    else
        unset KARTFRAME_PROBLEM_SENDABLE; log "problem report: no Sentry DSN, no Send report"
    fi
fi

# Not exec: the wrapper stays to stop the logger and write the report. A signal for the wrapper
# (Steam stopping the app) goes on to the game.
# The headset is in use: development builds and headless GPU runs on this machine wait while this
# file exists (KartFrame's build script does; other projects can check the same file).
HEADSET_MARK=${XDG_CACHE_HOME:-$HOME/.cache}/headset-in-use
log "starting $EXE"
touch "$SESSION/.start"
"$EXE" "$@" > "$SESSION/stdout.log" 2>&1 &
GAME_PID=$!
echo "kartframe $GAME_PID" > "$HEADSET_MARK" 2> /dev/null
# The player's answer to the crash question is acted on as soon as the game writes it.
if [ -n "$KARTFRAME_CRASH_DIR" ]; then
    ( while kill -0 "$GAME_PID" 2> /dev/null && [ ! -f "$CRASH_DIR/answer" ]; do sleep 1; done; crash_answer ) &
    CRASH_WATCH_PID=$!
fi
# Report a problem's Send report, for the whole run (and once more after it, for a press in its last second).
if [ "$KARTFRAME_PROBLEM_SENDABLE" = 1 ]; then
    ( while kill -0 "$GAME_PID" 2> /dev/null; do problem_send; sleep 1; done; problem_send ) &
    PROBLEM_WATCH_PID=$!
fi
# KARTFRAME_RECORD=raw records both panels as scanned out (framecorder; about 1.6 ms of GPU a frame)
# into the session folder, for questions the logs cannot settle (per-eye ghosting, flicker).
# The recorder starts 8 s in and only if the game is still there then (it once started after a game
# that had died at 3 s and recorded the headset for hours). It runs in its own session (setsid), so
# stopping it can reach everything it started (the framecorder-grab helper too). .rec-started marks
# that it really began.
REC_PID=
# Steam starts games with a short PATH (no ~/.local/bin), so look for the recorder by its full path too.
FRAMECORDER=$(command -v framecorder 2> /dev/null || ls "$HOME/.local/bin/framecorder" 2> /dev/null)
if [ -n "$KARTFRAME_RECORD" ] && [ -z "$FRAMECORDER" ]; then log "RECORDING NOT POSSIBLE: framecorder not found"; fi
if [ -n "$KARTFRAME_RECORD" ] && [ -n "$FRAMECORDER" ]; then
    rm -f "$SESSION/.rec-started"
    setsid bash -c 'for ((i = 0; i < 80; i++)); do kill -0 "$1" 2> /dev/null || exit 0; sleep 0.1; done
        touch "$2/.rec-started"; shift 2; exec "$@"' _ "$GAME_PID" "$SESSION" \
        "$FRAMECORDER" --view "${KARTFRAME_RECORD}" --fps "${KARTFRAME_RECORD_FPS:-120}" --qp 18 "$SESSION/panels.mkv" \
        > "$SESSION/framecorder.log" 2>&1 &
    REC_PID=$!
    log "recording the panels (framecorder --view $KARTFRAME_RECORD) into panels.mkv"
fi
# Anything of the recorder still alive (a finished process that nobody has waited for does not count).
rec_alive() {
    ps -o stat= --sid "$REC_PGID" 2> /dev/null | grep -q '^[^Z]' ||
        pgrep -f "framecorder .* $SESSION/panels.mkv" > /dev/null
}
# Stops the recorder in every case: not started yet (the waiting subshell is killed and never starts it),
# running (SIGINT to finish the file, then a bounded wait, then TERM and KILL). Runs once.
stop_recorder() {
    [ -n "$REC_PID" ] || return 0
    REC_PGID=$REC_PID; REC_PID=
    local n how=stopped
    if [ -f "$SESSION/.rec-started" ]; then
        kill -INT "$REC_PGID" 2> /dev/null
        for ((n = 0; n < 300; n++)); do rec_alive || break; sleep 0.1; done   # up to 30 s to finish the file
        if rec_alive; then
            how="stopped after TERM (SIGINT did not finish it)"
            kill -TERM -- "-$REC_PGID" 2> /dev/null; pkill -TERM -s "$REC_PGID" 2> /dev/null
            pkill -TERM -f "framecorder .* $SESSION/panels.mkv" 2> /dev/null
            for ((n = 0; n < 50; n++)); do rec_alive || break; sleep 0.1; done
        fi
        if rec_alive; then
            how="killed (SIGINT and TERM did not stop it)"
            kill -KILL -- "-$REC_PGID" 2> /dev/null; pkill -KILL -s "$REC_PGID" 2> /dev/null
            pkill -KILL -f "framecorder .* $SESSION/panels.mkv" 2> /dev/null
            sleep 0.5
        fi
        wait "$REC_PGID" 2> /dev/null
        rec_alive && log "WARNING: a recorder process is still alive for $SESSION/panels.mkv"
        log "recorder $how"
    else
        kill -TERM "$REC_PGID" 2> /dev/null; kill -TERM -- "-$REC_PGID" 2> /dev/null
        pkill -TERM -s "$REC_PGID" 2> /dev/null
        wait "$REC_PGID" 2> /dev/null
        log "recorder was never started (the game was gone before the 8 s were up)"
    fi
    # A leftover part file is the owner's to judge: logged, never deleted.
    if [ -f "$SESSION/panels.mkv.part" ] && ! rec_alive; then
        log "panels.mkv.part left in the session folder, $(stat -c %s "$SESSION/panels.mkv.part") bytes, no recorder alive"
    fi
}
trap 'kill -TERM "$GAME_PID" 2> /dev/null; stop_recorder' TERM INT HUP
rc=0
while kill -0 "$GAME_PID" 2> /dev/null; do
    wait "$GAME_PID"; rc=$?
done
trap - TERM INT HUP
rm -f "$HEADSET_MARK"
stop_recorder
log "game exited with status $rc"
[ -n "$VRT_PID" ] && { kill "$VRT_PID" 2> /dev/null; wait "$VRT_PID" 2> /dev/null; }
[ -n "$THERM_PID" ] && { kill "$THERM_PID" 2> /dev/null; wait "$THERM_PID" 2> /dev/null; }

# The game's own log: the newest console.log of this session, else what it printed.
GL=$(find "$STATE/Logs" -name console.log -newer "$SESSION/.start" 2> /dev/null | xargs -r ls -t 2> /dev/null | head -1)
if [ -n "$GL" ]; then cp "$GL" "$SESSION/game.log"; else log "no console.log from this run; the report reads stdout.log"; cp "$SESSION/stdout.log" "$SESSION/game.log"; fi
rm -f "$SESSION/.start"
[ -n "$PROBLEM_WATCH_PID" ] && wait "$PROBLEM_WATCH_PID" 2> /dev/null
# Crash report: the answer to an earlier one first (a send may still be under way), then this run's,
# when it crashed (the exit status and the game's crash_*.txt decide; this replaces an unanswered one).
if [ -f "$CRASH_PY" ]; then
    [ -n "$CRASH_WATCH_PID" ] && wait "$CRASH_WATCH_PID" 2> /dev/null
    crash_answer
    # 75 is the game asking for a restart into another game (the Mods page), not a crash.
    if [ "$rc" = 75 ]; then
        log "exit 75 is a restart, not a crash: no crash report"
    else
        RUN_LOG=$(ls -d "$STATE/Logs"/*_pid"$GAME_PID" 2> /dev/null | head -1)
        python3 -I "$CRASH_PY" prepare --session "$SESSION" --status "$rc" --run-log "$RUN_LOG" --app "$HERE" \
            --config "$STATE/Config.toml" --out "$CRASH_DIR"
        case $? in 0 | 3) ;; *) log "crash-report.py prepare failed" ;; esac
    fi
fi
REPORT=${KARTFRAME_REPORT_PY:-$HERE/tools/session-report.py}
if [ -f "$REPORT" ]; then
    set -- "$SESSION/game.log"; [ -s "$SESSION/vrtiming.log" ] && set -- "$@" "$SESSION/vrtiming.log"
    python3 -I "$REPORT" "$@" > "$SESSION/report.txt" 2>&1 || log "session-report exited non-zero"
else
    log "no session-report.py at $REPORT"
fi
# Machine load during the launch (lane AO), from thermal.tsv: other processes on the game's CPUs.
if [ -s "$SESSION/thermal.tsv" ]; then
    awk -v mask="$(awk '/^Cpus_allowed_list:/ {print $2}' /proc/$$/status)" '!/^#/ && NF >= 4 && $(NF - 1) != "-" { n++; o = $(NF - 1); r = $NF; g = $(NF - 2); so += o; sr += r; sg += g
            if (o > mo) mo = o; if (r > mr) mr = r; if (o >= 1) heavy++
            if (n == 1 || $2 > mh) mh = $2; sh += $2 }
         END { if (!n) exit
            printf "machine (thermal.tsv, %d s, CPUs %s): other processes on the game'"'"'s CPUs mean %.2f max %.2f CPUs, %d s with 1 or more; game %.2f CPUs; runnable threads mean %.1f max %d; hottest zone mean %.1f max %.1f C\n", n, mask, so / n, mo, heavy, sg / n, sr / n, mr, sh / n, mh
            if (so / n >= 1) print "WARNING: other processes used a CPU or more of the game'"'"'s CPUs on average (builds?): stutter from run-queue waits is expected; see the hitch lines'"'"' runq_ms" }' \
        "$SESSION/thermal.tsv" >> "$SESSION/report.txt" 2> /dev/null
fi
# Keep the newest sessions only.
KEEP=${KARTFRAME_KEEP_SESSIONS:-30}
ls -1d "$KFHOME"/sessions/2* 2> /dev/null | head -n -"$KEEP" | xargs -r rm -rf
# 75: the game asked for a restart (another game was chosen on the Mods page). A fresh wrapper run,
# with its own session, reads the new choice; KARTFRAME_RESTARTS stops a loop.
if [ "$rc" = 75 ] && [ "${KARTFRAME_RESTARTS:-0}" -lt 5 ]; then
    log "the game asked to restart; starting again"
    export KARTFRAME_RESTARTS=$(( ${KARTFRAME_RESTARTS:-0} + 1 ))
    exec bash "$HERE/$(basename "$0")" "${ORIG_ARGS[@]}"
fi
exit $rc
