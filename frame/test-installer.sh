#!/bin/bash
# Tests for install.sh, uninstall.sh, kartframe.sh and Config.frame.toml. Touches nothing real: a
# scratch Steam folder (a copy of shortcuts.vdf if there is one), a fake vrcmd on PATH, a fake game.
#   frame/test-installer.sh [SCRATCH_DIR]      (default ~/.cache/kf-test-installer, emptied first)
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/.." && pwd)
T=${1:-$HOME/.cache/kf-test-installer}
[ ! -e "$T" ] || [ -z "$(ls -A "$T")" ] || [ "$T" = "$HOME/.cache/kf-test-installer" ] || [ -f "$T/.kf-test-scratch" ] || { echo "$T is not this test's scratch dir (no .kf-test-scratch); refusing to empty it" >&2; exit 2; }
rm -rf "$T"; mkdir -p "$T"; : > "$T/.kf-test-scratch"
fails=0
ok() { echo "ok   $*"; }
bad() { echo "FAIL $*"; fails=$((fails + 1)); }
check() { local d=$1; shift; if "$@"; then ok "$d"; else bad "$d"; fi; }
has() { grep -q -- "$2" "$1"; }
REALHOME=$HOME
export KARTFRAME_SKIP_STEAM= HOME=$T/home XDG_DATA_HOME=$T/home/xdg   # XDG must stay unused
mkdir -p "$HOME"

# ---- Config.frame.toml: every key is one the parser reads, every value valid ----
python3 -I - "$HERE/Config.frame.toml" "$REPO/runtime/include/runtime_config.h" "$REPO/runtime/src/vr/openxr_integration.cpp" << 'PY' && ok "Config.frame.toml keys and values" || bad "Config.frame.toml keys and values"
import re, sys, tomllib
cfg = tomllib.load(open(sys.argv[1], "rb"))
src = open(sys.argv[2]).read()
known = set(re.findall(r'FindConfig\w*(?:<[^>]*>)?\(\s*document,\s*"(\w+)",\s*"(\w+)"', src))
known |= set(re.findall(r'readRangedFloat\("(\w+)"', src)) and {("vr", k) for k in re.findall(r'readRangedFloat\("(\w+)"', src)}
# [vr] keys the pacing code reads itself (openxr_integration.cpp ReadVrConfigText).
known |= {("vr", k) for k in re.findall(r'ReadVrConfigText\("(\w+)"', open(sys.argv[3]).read())} if len(sys.argv) > 3 else set()
errs = []
for sec, kv in cfg.items():
    for k, v in kv.items():
        if (sec, k) not in known: errs.append(f"unknown key {sec}.{k}")
v = cfg["vr"]
want = {("vr", "eye_resolution_scale"): 0.8, ("video", "resolution_multiplier"): 1.0, ("vr", "frame_interpolation_fps"): 1,
        ("vr", "menu_shader_quality"): 0, ("vr", "hand_steering"): True, ("vr", "foveated_rendering"): "low",
        ("vr", "passthrough"): False, ("vr", "adaptive_resolution"): False, ("diagnostics", "openxr_logging"): False}
for (s, k), w in want.items():
    if cfg[s][k] != w: errs.append(f"{s}.{k} = {cfg[s][k]!r}, want {w!r}")
if v["foveated_rendering"] not in ("off", "low", "medium", "high"): errs.append("foveated_rendering value")
if not 0 <= v["menu_shader_quality"] <= 3: errs.append("menu_shader_quality range")
if not 0.25 <= v["eye_resolution_scale"] <= 1.9: errs.append("eye_resolution_scale")
if "render_scale" in v: errs.append("render_scale is the old key")
for s, k in (("vr", "hud_distance_meters"), ("vr", "hud_width_meters")):
    if not isinstance(cfg[s][k], float) or cfg[s][k] <= 0: errs.append(k)
print("\n".join(errs)); sys.exit(1 if errs else 0)
PY

# ---- install.sh into a copied Steam folder ----
STEAM=$T/steam; mkdir -p "$STEAM/userdata/1/config"
REAL=$(ls "$REALHOME"/.local/share/Steam/userdata/*/config/shortcuts.vdf 2> /dev/null | head -1)   # read only, copied
[ -n "$REAL" ] && cp "$REAL" "$STEAM/userdata/1/config/shortcuts.vdf"
VDF=$STEAM/userdata/1/config/shortcuts.vdf
count() { python3 -I -c '
import importlib.util, sys
s = importlib.util.spec_from_file_location("c", sys.argv[1]); m = importlib.util.module_from_spec(s); s.loader.exec_module(m)
d = m.vdf_load(sys.argv[2])["shortcuts"]
print(sum(1 for v in d.values() if v.get("AppName") == sys.argv[3]) if len(sys.argv) > 3 else len(d))' "$HERE/steam-cef.py" "$VDF" "$@"; }
field() { python3 -I -c '
import importlib.util, sys
s = importlib.util.spec_from_file_location("c", sys.argv[1]); m = importlib.util.module_from_spec(s); s.loader.exec_module(m)
d = m.vdf_load(sys.argv[2])["shortcuts"]
print(next(v[sys.argv[4]] for v in d.values() if v.get("AppName") == sys.argv[3]))' "$HERE/steam-cef.py" "$VDF" "$@"; }
# The copy of the owner's Steam config may already hold KartFrame shortcuts (a real dev install):
# remove them from the copy so the counts below start from a clean state.
python3 -I -c '
import importlib.util, sys
s = importlib.util.spec_from_file_location("c", sys.argv[1]); m = importlib.util.module_from_spec(s); s.loader.exec_module(m)
data = m.vdf_load(sys.argv[2]); d = data["shortcuts"]
keep = [v for v in d.values() if not str(v.get("AppName", "")).startswith("KartFrame")]
data["shortcuts"] = {str(i): v for i, v in enumerate(keep)}
m.vdf_save(sys.argv[2], data)' "$HERE/steam-cef.py" "$VDF"
BEFORE=$(count)
BUILD=$T/build; mkdir -p "$BUILD/resources" "$BUILD/wii_bootstrap"
printf '#!/bin/bash\necho fake game\n' > "$BUILD/kartframe"; chmod +x "$BUILD/kartframe"
echo x > "$BUILD/dsp_coef.bin"; echo x > "$BUILD/resources/a"
export KARTFRAME_APP=$T/app KARTFRAME_HOME=$T/kfhome KARTFRAME_STEAM_DIR=$STEAM
"$HERE/install.sh" "$BUILD" > "$T/install1.log" 2>&1; check "install.sh from a build tree exits 0" test $? -eq 0
K=$T/kfhome
check "binary and resources copied to KARTFRAME_HOME/bin" test -x "$K/bin/kartframe" -a -f "$K/bin/dsp_coef.bin" -a -f "$K/bin/resources/a"
check "portable.txt and seeded UserData/Config.toml" test -f "$K/portable.txt" && has "$K/UserData/Config.toml" "dvd_root = \"$K/game/DATA\""
check "wrapper, tools, config installed" test -x "$T/app/kartframe.sh" -a -f "$T/app/tools/vrtiming.py" -a -f "$T/app/tools/session-report.py" -a -f "$T/app/Config.frame.toml" -a ! -e "$T/app/kartframe"
check "shortcut added once, as KartFrame Wii" test "$(count 'KartFrame Wii')" = 1 -a "$(count KartFrame)" = 0
check "shortcut count grew by one" test "$(count)" = $((BEFORE + 1))
check "launch options run the wrapper" test "$(field 'KartFrame Wii' LaunchOptions)" = "\"$T/app/kartframe.sh\" %command%"
check "exe is the installed binary" test "$(field 'KartFrame Wii' Exe)" = "\"$K/bin/kartframe\""
"$HERE/install.sh" "$BUILD" > "$T/install2.log" 2>&1
check "second install updates, not duplicates" test "$(count 'KartFrame Wii')" = 1
# A shortcut from 1.1.0 or older is still called KartFrame: the install renames it and keeps its appid.
OLDID=$(field 'KartFrame Wii' appid)
python3 -I -c '
import importlib.util, sys
s = importlib.util.spec_from_file_location("c", sys.argv[1]); m = importlib.util.module_from_spec(s); s.loader.exec_module(m)
data = m.vdf_load(sys.argv[2])
for v in data["shortcuts"].values():
    if v.get("AppName") == "KartFrame Wii": v["AppName"] = "KartFrame"
m.vdf_save(sys.argv[2], data)' "$HERE/steam-cef.py" "$VDF"
"$HERE/install.sh" "$BUILD" > "$T/install-rename.log" 2>&1
check "an old KartFrame shortcut is renamed, not added again" test "$(count 'KartFrame Wii')" = 1 -a "$(count KartFrame)" = 0 -a "$(count)" = $((BEFORE + 1))
check "  and keeps its appid" test "$(field 'KartFrame Wii' appid)" = "$OLDID"
mkdir -p "$T/art"; echo png > "$T/art/p.png"; echo png > "$T/art/icon.png"
"$HERE/install.sh" --art "$T/art" "$BUILD" > "$T/install3.log" 2>&1
APPID=$(field 'KartFrame Wii' appid)
check "art copied under the appid" test -f "$STEAM/userdata/1/config/grid/${APPID}p.png" -a -f "$STEAM/userdata/1/config/grid/${APPID}_icon.png"

# ---- art.py: our logo over the downloaded portrait and wide (kartframe-mods art-title), or the art as it is ----
# KARTFRAME_ART_SRC stands in for SteamGridDB: PNGs of the right sizes. A fake helper writes "logo <layout>".
SG=$T/sgdb; mkdir -p "$SG"
python3 -I - "$SG" << 'PY'
import struct, sys, zlib
def png(path, w, h):  # a grey PNG of w x h
    chunk = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
    rows = b''.join(b'\x00' + b'\x90' * (3 * w) for _ in range(h))
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
                           + chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b''))
for n, w, h in (('p', 600, 900), ('wide', 920, 430), ('hero', 1920, 620)):
    png(f'{sys.argv[1]}/{n}.png', w, h)
PY
cat > "$T/helper-ok" << 'SH'
#!/bin/bash
echo "$*" >> "${0%/*}/helper.log"
while [ $# -gt 0 ]; do case $1 in --out) out=$2; shift ;; --layout) lay=$2; shift ;; esac; shift; done
echo "logo $lay" > "$out"
SH
printf '#!/bin/bash\necho "art-title: the art is 1x1, the wide layout needs 920x430" >&2\nexit 1\n' > "$T/helper-bad"
chmod +x "$T/helper-ok" "$T/helper-bad"
artpy() { local g=$1; shift; rm -rf "$g"; env KARTFRAME_ART_SRC="$SG" python3 "$HERE/art/art.py" --grid "$g" --appid 7 --home "$T/arthome" --sgdb yes "$@"; }
artpy "$T/g1" --helper "$T/helper-ok" > "$T/art1.log" 2>&1
check "art.py: the portrait and wide get our logo" test "$(cat "$T/g1/7p.png")" = "logo portrait" -a "$(cat "$T/g1/7.png")" = "logo wide"
check "art.py: the hero as it is" cmp -s "$T/g1/7_hero.png" "$SG/hero.png"
check "  and the logo slot is logo.png" cmp -s "$T/g1/7_logo.png" "$HERE/art/logo.png"
check "art.py: the helper got the shipped logo" has "$T/helper.log" "--logo $HERE/art/logo.png"
check "art.py: says so" has "$T/art1.log" "wide: our logo in place of the game's title"
artpy "$T/g2" --helper "$T/helper-bad" > "$T/art2.log" 2>&1
check "art.py: a failing helper leaves the art as it is" cmp -s "$T/g2/7.png" "$SG/wide.png"
check "  and says why" has "$T/art2.log" "wide: could not put our logo on, so the game's own title stays (art-title: the art is 1x1"
artpy "$T/g3" --helper "$T/no-such-helper" > "$T/art3.log" 2>&1
check "art.py: no helper: the art as it is" cmp -s "$T/g3/7p.png" "$SG/p.png"
check "  and says so" has "$T/art3.log" "p: no kartframe-mods to put our logo on"
if [ -n "$KF_MODS_TOOL" ] && [ -x "$KF_MODS_TOOL" ]; then
    artpy "$T/g4" --helper "$KF_MODS_TOOL" > "$T/art4.log" 2>&1
    check "art.py with the real kartframe-mods: composited PNGs of the right size" python3 -I -c '
import struct, sys
for f, w, h in ((sys.argv[1] + "/7p.png", 600, 900), (sys.argv[1] + "/7.png", 920, 430)):
    d = open(f, "rb").read(24)
    assert d[:8] == b"\x89PNG\r\n\x1a\n" and struct.unpack(">II", d[16:24]) == (w, h), f
' "$T/g4"
    check "  and not the art as it is" bash -c "! cmp -s '$T/g4/7.png' '$SG/wide.png' && grep -q 'p: our logo in place' '$T/art4.log'"
else
    echo "skip  art.py with the real kartframe-mods (set KF_MODS_TOOL)"
fi
# install.sh hands art.py the helper it installed (a build tree's kartframe-mods goes to KARTFRAME_HOME/bin)
cp "$T/helper-ok" "$BUILD/kartframe-mods"
KARTFRAME_ART_SGDB=auto KARTFRAME_ART_SRC=$SG "$HERE/install.sh" "$BUILD" > "$T/install-art.log" 2>&1
check "install.sh: art.py uses the installed kartframe-mods" test "$(cat "$STEAM/userdata/1/config/grid/${APPID}.png")" = "logo wide"
rm -f "$BUILD/kartframe-mods" "$K/bin/kartframe-mods"
KARTFRAME_APP=$T/app-dev "$HERE/install.sh" --dev "$BUILD" > "$T/install4.log" 2>&1
check "--dev adds a separate shortcut" test "$(count 'KartFrame (dev)')" = 1 -a "$(count 'KartFrame Wii')" = 1
check "--dev copies the build to bin and points at it" test "$(field 'KartFrame (dev)' Exe)" = "\"$K/bin/kartframe\"" -a -x "$T/app-dev/kartframe.sh"
# a tarball (top folder or flat)
mkdir -p "$T/tb/kartframe-1"; cp -r "$BUILD"/* "$T/tb/kartframe-1/"; tar -czf "$T/rel.tar.gz" -C "$T/tb" kartframe-1
rm -rf "$T/app"; "$HERE/install.sh" "$T/rel.tar.gz" > "$T/install5.log" 2>&1
check "tarball unpacks into the app dir only" test -x "$T/app/kartframe" -a -f "$T/app/resources/a"
mkdir -p "$T/kf"; mkdir -p "$KARTFRAME_HOME/game"; mkdir -p "$HOME/.local/share/WiiCompiled"; echo mine > "$HOME/.local/share/WiiCompiled/x"; echo save > "$KARTFRAME_HOME/keep.txt"
"$HERE/uninstall.sh" > "$T/un1.log" 2>&1
check "uninstall removes shortcut and app" test "$(count 'KartFrame Wii')" = 0 -a ! -d "$T/app"
check "uninstall keeps the dev shortcut and the user data" test "$(count 'KartFrame (dev)')" = 1 -a -f "$KARTFRAME_HOME/keep.txt"
KARTFRAME_APP=$T/app-dev "$HERE/uninstall.sh" --dev > "$T/un2.log" 2>&1
check "uninstall --dev removes it" test "$(count 'KartFrame (dev)')" = 0 -a "$(count)" = "$BEFORE"
python3 "$HERE/steam-cef.py" --vdf "$VDF" --name KartFrame --exe '"x"' --startdir '"y"' > /dev/null
"$HERE/uninstall.sh" > "$T/un-old.log" 2>&1
check "uninstall also removes a shortcut still called KartFrame" test "$(count KartFrame)" = 0 -a "$(count)" = "$BEFORE"
"$HERE/uninstall.sh" --purge > "$T/un3.log" 2>&1
check "--purge removes KARTFRAME_HOME only" test ! -e "$KARTFRAME_HOME" -a -f "$HOME/.local/share/WiiCompiled/x"

# ---- kartframe.sh with a fake vrcmd, fake vrtiming and a fake game ----
unset KARTFRAME_STEAM_DIR
W=$T/w; mkdir -p "$W/bin" "$W/app/tools" "$W/openvr" "$W/svr" "$W/home/bin"
export KARTFRAME_HOME=$W/home KARTFRAME_STEAMVR_DIR=$W/svr KARTFRAME_VRSETTINGS=$W/vrsettings.json
touch "$W/svr/libopenvr_api.so"
cp "$HERE/kartframe.sh" "$HERE/Config.frame.toml" "$W/app/"; cp "$HERE/tools/session-report.py" "$W/app/tools/"
cat > "$W/app/tools/vrtiming.py" << 'PY'
import sys, time
open(sys.argv[2], "w").write("fake vrtiming\n"); time.sleep(60)
PY
cat > "$W/bin/vrcmd" << 'SH'
#!/bin/bash
echo "$@" >> "$FAKE_VRCMD_LOG"
[ -n "$FAKE_VRCMD_NOWRITE" ] && exit 0
python3 -I - "$2" "$3" "$FAKE_VRSETTINGS" << 'PY'
import json, os, sys
key, val, path = sys.argv[1:]
sec, name = key.rsplit(".", 1)
d = json.load(open(path)) if os.path.exists(path) else {}
d.setdefault(sec, {})[name] = int(val)
json.dump(d, open(path, "w"))
PY
SH
cat > "$W/home/bin/kartframe" << 'SH'
#!/bin/bash
D=$(dirname "$0")/../UserData/Logs/run1; mkdir -p "$D"; [ -f "$(dirname "$0")/../portable.txt" ] || echo "NO PORTABLE" > "$D/bad"
{ echo "env FDM=$DISABLE_VULKAN_FDM_INJECTION_LAYER TU=$TU_DEBUG PACING=$KARTFRAME_PACING HZ=$KARTFRAME_REFRESH_HZ SCALE=$KARTFRAME_RENDER_SCALE GX=$KARTFRAME_GX_THREAD IM=$KARTFRAME_INTERP_MAX_MS WL=$KARTFRAME_WORKER_LOCK MC=$KARTFRAME_MENU_CONTROLLERS"; echo "eye px: $KARTFRAME_EYE_PX"; echo "args: $*"; echo "mods tool: $KARTFRAME_MODS_TOOL"; } > "$D/console.log"
echo "mask $(awk '/^Cpus_allowed_list:/ {print $2}' /proc/self/status)"; echo "game stdout"; sleep 3
SH
chmod +x "$W/bin/vrcmd" "$W/home/bin/kartframe" "$W/app/kartframe.sh"
export FAKE_VRCMD_LOG=$W/vrcmd.log FAKE_VRSETTINGS=$KARTFRAME_VRSETTINGS
run() { env PATH="$W/bin:$PATH" SteamAppId=4242 "$@" "$W/app/kartframe.sh" "$W/home/bin/kartframe" --steamarg > "$W/out.txt" 2>&1; echo $? > "$W/rc"; }
run
S=$KARTFRAME_HOME/sessions/latest
check "wrapper exits with the game's status" test "$(cat "$W/rc")" = 0
for k in preferredRefreshRate=90 framesToThrottle=0 additionalFramesToPredict=0 motionSmoothingOverride=2 resolutionOverride=1728; do
    check "vrcmd --set-settings-int steam.app.4242.${k%=*} ${k#*=}" has "$W/vrcmd.log" "^--set-settings-int steam.app.4242.${k%=*} ${k#*=}\$"
done
check "read-back logged as matching" has "$S/launch.log" "read-back: 5 of 5"
check "game log copied into the session" has "$S/game.log" "args: --steamarg"
check "vrtiming.log written" has "$S/vrtiming.log" "fake vrtiming"
check "report.txt written" test -s "$S/report.txt"
check "stdout.log written" has "$S/stdout.log" "game stdout"
check "portable.txt made" test -f "$KARTFRAME_HOME/portable.txt"
check "wrapper never uses WiiCompiled/XDG" test ! -e "$XDG_DATA_HOME/WiiCompiled"
check "Config.toml seeded with the game path" has "$KARTFRAME_HOME/UserData/Config.toml" "dvd_root = \"$KARTFRAME_HOME/game/DATA\""
check "vrtiming logger stopped at exit" test -z "$(pgrep -f "$W/app/tools/vrtiming.py")"
check "defaults: sysmem (foveation through the shading rate attachment), no other switches" has "$S/game.log" "env FDM= TU=sysmem PACING="
check "sysmem logged with the reason" has "$S/launch.log" "TU_DEBUG=sysmem (foveation low through the shading rate attachment"
check "defaults: 90 Hz handed to the game, no render_scale override" has "$S/game.log" "PACING= HZ=90 SCALE= "
check "defaults: the game gets the same 1728" has "$S/game.log" "^eye px: 1728\$"
check "and logged with where it came from" has "$S/launch.log" "eye size 1728 per eye (Config.toml eye_resolution_scale 0.800000)"
check "defaults: GX thread on, interpolation window 33 ms, narrow worker lock" has "$S/game.log" "GX=1 IM=33 WL=narrow MC=eyes$"
check "worker lock default logged" has "$S/launch.log" "KARTFRAME_WORKER_LOCK=narrow"
check "defaults logged" has "$S/launch.log" "KARTFRAME_GX_THREAD=1: GX thread on"
check "menu controllers default eyes, logged" has "$S/launch.log" "KARTFRAME_MENU_CONTROLLERS=eyes: controllers and the ray in front"
sleep 1
run KARTFRAME_MENU_CONTROLLERS=off
check "KARTFRAME_MENU_CONTROLLERS=off overrides the eyes default" has "$S/game.log" "WL=narrow MC=off$"
check "off logged" has "$S/launch.log" "KARTFRAME_MENU_CONTROLLERS=off:"
sleep 1
run KARTFRAME_MENU_CONTROLLERS=projected
check "KARTFRAME_MENU_CONTROLLERS=projected passed through" has "$S/game.log" "WL=narrow MC=projected$"
sleep 1
run KARTFRAME_MENU_CONTROLLERS=junk
check "a bad menu-controllers value falls back to eyes" has "$S/game.log" "WL=narrow MC=eyes$"
sleep 1
run KARTFRAME_STEREO_PACKED=0
check "eyes without the packed swapchain becomes off, logged" has "$S/launch.log" "needs KARTFRAME_STEREO_PACKED=1, using off"
check "eyes without packed: the game gets off" has "$S/game.log" "WL=narrow MC=off$"
sleep 1
run KARTFRAME_GX_THREAD=0 KARTFRAME_INTERP_MAX_MS=0
check "KARTFRAME_GX_THREAD=0 turns the GX thread off, INTERP_MAX_MS=0 the window" has "$S/game.log" "GX=0 IM= WL=narrow MC=eyes$"
sleep 1
run KARTFRAME_GX_THREAD=off KARTFRAME_INTERP_MAX_MS=50 KARTFRAME_WORKER_LOCK=full
check "GX thread off spelled out, window 50, full worker lock" has "$S/game.log" "GX=0 IM=50 WL=full MC=eyes$"
check "full worker lock logged" has "$S/launch.log" "KARTFRAME_WORKER_LOCK=full"
sleep 1
run KARTFRAME_GX_THREAD=1 KARTFRAME_INTERP_MAX_MS=junk KARTFRAME_WORKER_LOCK=junk
check "a bad window falls back to 33, a bad lock mode to narrow" has "$S/game.log" "GX=1 IM=33 WL=narrow MC=eyes$"
sleep 1
run KARTFRAME_REFRESH_HZ=120
check "KARTFRAME_REFRESH_HZ=120 overrides the 90 default" has "$S/game.log" "HZ=120 "
sleep 1
run KARTFRAME_SYSMEM=0
check "KARTFRAME_SYSMEM=0 turns sysmem off" has "$S/game.log" "env FDM= TU= PACING="
sleep 1
sed -i 's/^foveated_rendering = .*/foveated_rendering = "off"/' "$KARTFRAME_HOME/UserData/Config.toml"; run
check "foveated_rendering off: sysmem on" has "$S/game.log" "env FDM= TU=sysmem PACING="
sleep 1
run KARTFRAME_SYSMEM=0
check "foveated_rendering off, KARTFRAME_SYSMEM=0: no sysmem" has "$S/game.log" "env FDM= TU= PACING="
sed -i 's/^foveated_rendering = .*/foveated_rendering = "low"/' "$KARTFRAME_HOME/UserData/Config.toml"
sleep 1
run KARTFRAME_FOVEATION_PATH=fdm
check "density maps asked for with foveation on: no sysmem" has "$S/game.log" "env FDM= TU= PACING="
check "no sysmem logged with the reason" has "$S/launch.log" "TU_DEBUG=sysmem not set: KARTFRAME_FOVEATION_PATH=fdm with \\[vr\\] foveated_rendering low"
sleep 1
run KARTFRAME_FOVEATION_PATH=fdm KARTFRAME_SYSMEM=1
check "KARTFRAME_SYSMEM=1 forces sysmem with density maps and foveation on" has "$S/game.log" "env FDM= TU=sysmem PACING="
sleep 1
# mismatch logged
echo '{"steam.app.4242": {"preferredRefreshRate": 72, "framesToThrottle": 0}}' > "$KARTFRAME_VRSETTINGS"; run FAKE_VRCMD_NOWRITE=1
check "mismatch logged when SteamVR dropped the settings" has "$KARTFRAME_HOME/sessions/latest/launch.log" "MISMATCH steam.app.4242.preferredRefreshRate"
check "missing settings logged as mismatches, not as passed" has "$KARTFRAME_HOME/sessions/latest/launch.log" "read-back: 1 of 5"
sleep 1
# switches and session.env
printf 'KARTFRAME_SYSMEM=1\nKARTFRAME_SESSION_ENV_ONCE=1\n' > "$KARTFRAME_HOME/session.env"
run KARTFRAME_FDM_LAYER=0 KARTFRAME_PACING=pipelined KARTFRAME_REFRESH_HZ=90
S=$KARTFRAME_HOME/sessions/latest
check "A/B switches reach the game" has "$S/game.log" "env FDM=1 TU=sysmem PACING=pipelined"
check "90 Hz choice applied" has "$W/vrcmd.log" "preferredRefreshRate 90"
check "session.env deleted after use, copy kept" test ! -f "$KARTFRAME_HOME/session.env" -a -f "$S/session.env"
sleep 1
# refresh rate from the config, eye size and render_scale switches (lane AG)
sed -i 's/^refresh_rate = .*/refresh_rate = 120/' "$KARTFRAME_HOME/UserData/Config.toml"; : > "$FAKE_VRCMD_LOG"
run KARTFRAME_EYE_PX=2048 KARTFRAME_RENDER_SCALE=1.25
S=$KARTFRAME_HOME/sessions/latest
check "Config.toml refresh_rate 120 reaches SteamVR" has "$W/vrcmd.log" "preferredRefreshRate 120"
check "and the game" has "$S/game.log" "HZ=120 SCALE=1.25"
check "KARTFRAME_EYE_PX sets SteamVR's size" has "$W/vrcmd.log" "resolutionOverride 2048"
check "KARTFRAME_EYE_PX goes to the game too" has "$S/game.log" "^eye px: 2048\$"
sleep 1
: > "$FAKE_VRCMD_LOG"; run KARTFRAME_EYE_PX=big KARTFRAME_REFRESH_HZ=75
S=$KARTFRAME_HOME/sessions/latest
check "a bad eye size falls back to the config's 1728" has "$W/vrcmd.log" "resolutionOverride 1728"
check "a bad eye size is logged" has "$S/launch.log" "KARTFRAME_EYE_PX=big is not a size from 1024 to 4096, ignored"
check "a bad rate falls back to 90 (env wins over the config)" has "$S/game.log" "HZ=90"
sed -i 's/^refresh_rate = .*/refresh_rate = 90/' "$KARTFRAME_HOME/UserData/Config.toml"
sleep 1
# eye size from the config: [vr] eye_resolution_scale of 2160, the old render_scale (of 1728) when the new key is absent
CFG=$KARTFRAME_HOME/UserData/Config.toml
eyeres() { # <description> <expected px> <env...>: the SteamVR size and the game's agree
    local d=$1 px=$2; shift 2; : > "$FAKE_VRCMD_LOG"; run "$@"; S=$KARTFRAME_HOME/sessions/latest
    check "$d: SteamVR asked for $px" has "$W/vrcmd.log" "^--set-settings-int steam.app.4242.resolutionOverride $px\$"
    check "$d: the game gets $px" has "$S/game.log" "^eye px: $px\$"
    sleep 1
}
cp "$CFG" "$W/Config.eyeres.bak"
sed -i 's/^eye_resolution_scale = .*/eye_resolution_scale = 1.000000/' "$CFG"
eyeres "eye_resolution_scale 1.0" 2160
sed -i 's/^eye_resolution_scale = .*/eye_resolution_scale = 0.85/' "$CFG"
eyeres "eye_resolution_scale 0.85" 1836
eyeres "KARTFRAME_RENDER_SCALE=1.25 over the config" 2700 KARTFRAME_RENDER_SCALE=1.25
sed -i 's/^eye_resolution_scale = .*/eye_resolution_scale = 9/' "$CFG"
eyeres "an out-of-range key still limited to 4096" 4096
sed -i 's/^eye_resolution_scale = .*/render_scale = 1.000000/' "$CFG"
eyeres "an old config, render_scale 1.0 only" 1728
sed -i 's/^render_scale = .*/render_scale = 1.25/' "$CFG"
eyeres "an old config, render_scale 1.25 only" 2160
sed -i 's/^render_scale = .*/eye_resolution_scale = 0.6\nrender_scale = 1.25/' "$CFG"
eyeres "the new key wins over the old one" 1296
grep -v '^\(eye_resolution_scale\|render_scale\) = ' "$CFG" > "$CFG.tmp" && mv "$CFG.tmp" "$CFG"
eyeres "neither key: the 0.8 default" 1728
cp "$W/Config.eyeres.bak" "$CFG"
# game choice (the Mods page): mods/selected starts an installed pack; exit 75 restarts with the new choice
mkdir -p "$W/home/mods/deluxe-x/bin"
cat > "$W/home/mods/deluxe-x/bin/kartframe" << 'SH'
#!/bin/bash
D=$KARTFRAME_HOME/UserData/Logs/run1; mkdir -p "$D"; echo "pack deluxe-x args: $*" > "$D/console.log"
if [ -f "$KARTFRAME_HOME/restart-once" ]; then rm -f "$KARTFRAME_HOME/restart-once"; echo base > "$KARTFRAME_HOME/mods/selected"; exit 75; fi
sleep 1
SH
chmod +x "$W/home/mods/deluxe-x/bin/kartframe"
echo deluxe-x > "$W/home/mods/selected"; run
check "mods/selected starts the chosen pack" has "$KARTFRAME_HOME/sessions/latest/game.log" "pack deluxe-x args: --steamarg"
check "game choice logged" has "$KARTFRAME_HOME/sessions/latest/launch.log" "game choice: deluxe-x"
sleep 1
echo 'nope/../x' > "$W/home/mods/selected"; run
check "a choice that is not installed starts the base game" has "$KARTFRAME_HOME/sessions/latest/game.log" "args: --steamarg"
check "and says so" has "$KARTFRAME_HOME/sessions/latest/launch.log" "is not installed; starting the base game"
sleep 1
cp "$REPO/frame/tools/crash-report.py" "$W/app/tools/"  # the restart below must not prepare a crash report
echo deluxe-x > "$W/home/mods/selected"; touch "$W/home/restart-once"; run
check "exit 75 restarts the wrapper" bash -c "grep -qs 'the game asked to restart' '$KARTFRAME_HOME'/sessions/2*/launch.log"
check "the restart starts the new choice (base)" bash -c "! grep -q 'pack deluxe-x' '$KARTFRAME_HOME/sessions/latest/game.log'"
check "restart ends with the game's status" test "$(cat "$W/rc")" = 0
check "a restart is not a crash: no crash report" bash -c "grep -qs 'exit 75 is a restart, not a crash' '$KARTFRAME_HOME'/sessions/2*/launch.log && ! test -e '$KARTFRAME_HOME/crash-report/whats-sent.txt'"
rm -f "$W/app/tools/crash-report.py"
mkdir -p "$W/app/kit"; echo '{"fingerprint":"kitA"}' > "$W/app/kit/kit.json"; echo kitA > "$W/home/bin/kartframe.fingerprint"
echo kitB > "$W/home/mods/deluxe-x/bin/kartframe.fingerprint"; echo deluxe-x > "$W/home/mods/selected"; sleep 1; run
check "a pack built for another kit gives way to the base game" has "$KARTFRAME_HOME/sessions/latest/launch.log" "game choice deluxe-x: the game was built for another kit"
check "and the base game starts" test "$(cat "$W/rc")" = 0
rm -rf "$W/app/kit" "$W/home/bin/kartframe.fingerprint" "$W/home/mods"
sleep 1
# Steam's launchers in front of the game in %command%: the game is still found, and the kit check and game choice see it
mkdir -p "$W/app/kit"; echo '{"fingerprint":"kitA"}' > "$W/app/kit/kit.json"; echo kitA > "$W/home/bin/kartframe.fingerprint"
printf '#!/bin/bash\necho "launcher ran: $*" > "%s/launcher-ran"\n' "$W" > "$W/bin/steam-launch-wrapper"; cp "$W/bin/steam-launch-wrapper" "$W/bin/reaper"
chmod +x "$W/bin/steam-launch-wrapper" "$W/bin/reaper"
env PATH="$W/bin:$PATH" SteamAppId=4242 "$W/app/kartframe.sh" steam-launch-wrapper --oom-score-adjust 900 -- "$W/bin/reaper" SteamLaunch AppId=4242 -- \
    "$W/home/bin/kartframe" --steamarg > "$W/out.txt" 2>&1; echo $? > "$W/rc"
check "launchers in %command%: the game starts" test "$(cat "$W/rc")" = 0
check "launchers in %command%: only the game's own arguments reach it" has "$KARTFRAME_HOME/sessions/latest/game.log" "^args: --steamarg$"
check "launchers in %command%: the kit check passes" bash -c "! grep -q 'REFUSING' '$KARTFRAME_HOME/sessions/latest/launch.log'"
check "launchers in %command%: Steam's command logged" has "$KARTFRAME_HOME/sessions/latest/launch.log" "steam command: steam-launch-wrapper --oom-score-adjust 900"
check "launchers in %command%: the launchers are not run" test ! -e "$W/launcher-ran"
mkdir -p "$W/home/mods/deluxe-x/bin"; printf '#!/bin/bash\nmkdir -p "$KARTFRAME_HOME/UserData/Logs/run1"; echo "pack deluxe-x args: $*" > "$KARTFRAME_HOME/UserData/Logs/run1/console.log"\n' > "$W/home/mods/deluxe-x/bin/kartframe"
chmod +x "$W/home/mods/deluxe-x/bin/kartframe"; echo kitA > "$W/home/mods/deluxe-x/bin/kartframe.fingerprint"; echo deluxe-x > "$W/home/mods/selected"; sleep 1
env PATH="$W/bin:$PATH" SteamAppId=4242 "$W/app/kartframe.sh" steam-launch-wrapper -- "$W/bin/reaper" SteamLaunch AppId=4242 -- \
    "$W/home/bin/kartframe" > "$W/out.txt" 2>&1; echo $? > "$W/rc"
check "launchers in %command%: the Mods page's game choice still applies" has "$KARTFRAME_HOME/sessions/latest/launch.log" "game choice: deluxe-x"
rm -rf "$W/app/kit" "$W/home/bin/kartframe.fingerprint" "$W/home/mods" "$W/bin/steam-launch-wrapper" "$W/bin/reaper"
sleep 1
# the Mods page's helper: the kit's kartframe-mods writes status.toml at each start, without the Steam
# runtime's library paths, and the game gets its path
mkdir -p "$W/app/kit/bin"
cat > "$W/app/kit/bin/kartframe-mods" << 'SH'
#!/bin/bash
echo "helper: $* LD=${LD_LIBRARY_PATH:-}${LD_PRELOAD:-} app=$KARTFRAME_APP" >> "$KARTFRAME_HOME/helper-calls.log"
SH
chmod +x "$W/app/kit/bin/kartframe-mods"
run LD_LIBRARY_PATH=/steam-runtime/lib LD_PRELOAD=
sleep 1
check "kartframe.sh runs the kit's helper: status --write, no LD_LIBRARY_PATH" has "$KARTFRAME_HOME/helper-calls.log" "^helper: status --write LD= app=$W/app\$"
check "the game gets the helper's path" has "$KARTFRAME_HOME/sessions/latest/game.log" "mods tool: $W/app/kit/bin/kartframe-mods"
rm -rf "$W/app/kit" "$KARTFRAME_HOME/helper-calls.log"
sleep 1
# CPU cores: a Steam launch starts the wrapper on a narrow mask (taskset -c 0-1 stands in for 0-4)
runts() { local m=$1; shift; taskset -c "$m" env PATH="$W/bin:$PATH" SteamAppId=4242 "$@" "$W/app/kartframe.sh" "$W/home/bin/kartframe" > "$W/out.txt" 2>&1; echo $? > "$W/rc"; }
LAST=$(( $(nproc --all) - 1 ))
if command -v taskset > /dev/null && [ "$LAST" -ge 3 ]; then
    runts 0-1
    check "started on 0-1: the game gets every core" has "$S/stdout.log" "^mask 0-$LAST\$"
    check "mask logged with where it started" has "$S/launch.log" "CPU cores: 0-$LAST (started on 0-1;"
    check "thermal.tsv header names the new mask" has "$S/thermal.tsv" "of $((LAST + 1)): 0-$LAST"
    sleep 1
    runts 0-1 KARTFRAME_ALL_CORES=0
    check "KARTFRAME_ALL_CORES=0 keeps 0-1" has "$S/stdout.log" "^mask 0-1\$"
    check "keep logged" has "$S/launch.log" "CPU cores: kept as started (0-1;"
    sleep 1
    runts 0-1 KARTFRAME_CORES=2-3
    check "KARTFRAME_CORES=2-3 sets 2-3" has "$S/stdout.log" "^mask 2-3\$"
    sleep 1
    runts 0-1 KARTFRAME_CORES=junk
    check "a bad KARTFRAME_CORES keeps the mask, logged" has "$S/stdout.log" "^mask 0-1\$"
    check "bad value logged" has "$S/launch.log" "KARTFRAME_CORES=junk is not all"
    sleep 1
    runts 0-$LAST
    check "already on every core: nothing to do, logged" has "$S/launch.log" "CPU cores: 0-$LAST (already)"
    sleep 1
fi
# kit check
mkdir -p "$W/app/kit"; echo '{"fingerprint":"kitA"}' > "$W/app/kit/kit.json"; echo kitB > "$W/home/bin/kartframe.fingerprint"
run
check "kit mismatch refuses (exit 78)" test "$(cat "$W/rc")" = 78
check "refusal logged" has "$KARTFRAME_HOME/sessions/latest/launch.log" "REFUSING TO START"
sleep 1
echo kitA > "$W/home/bin/kartframe.fingerprint"; run
check "matching kit starts" test "$(cat "$W/rc")" = 0
sleep 1
# After an app update (a new kit): with the app's setup.sh the wrapper brings the game over before it starts.
# A stand-in setup.sh: update/--profile write the kit's fingerprint (unless SETUP_FAILS), plan prints $W/plan.
cat > "$W/app/setup.sh" << SH
echo "setup.sh \$* LD=\${LD_LIBRARY_PATH:-}" >> "$W/setup-calls.log"
[ -f "$W/setup-fails" ] && exit 1
case \$1 in
    update) echo kitA > "\$KARTFRAME_HOME/bin/kartframe.fingerprint" ;;
    --profile) echo kitA > "\$KARTFRAME_HOME/mods/\$2/bin/kartframe.fingerprint" ;;
    plan) cat "$W/plan" ;;
    commit) d=\$KARTFRAME_HOME/bin; [ "\${2:-}" = --profile ] && d=\$KARTFRAME_HOME/mods/\$3/bin; rm -rf "\$d"; mv "\$d.next" "\$d" ;;
esac
SH
mkdir -p "$W/app/kit/bin"
printf '#!/bin/bash\necho "helper: $* running=${KARTFRAME_MODS_GAME_RUNNING:-}" >> "$KARTFRAME_HOME/helper-calls.log"\n' > "$W/app/kit/bin/kartframe-mods"
chmod +x "$W/app/kit/bin/kartframe-mods"
sc() { grep -c "^setup.sh $1" "$W/setup-calls.log" 2> /dev/null; }
echo kitB > "$W/home/bin/kartframe.fingerprint"; run LD_LIBRARY_PATH=/steam-runtime/lib
check "update: a stale base game is updated before it starts" bash -c "[ \$(cat '$W/rc') = 0 ] && grep -q 'base game updated for this kit' '$S/launch.log'"
check "update: setup.sh update ran once, without the Steam runtime's library paths" bash -c "[ \$(grep -c '^setup.sh update LD=\$' '$W/setup-calls.log') = 1 ]"
sleep 1
touch "$W/setup-fails"; echo kitB > "$W/home/bin/kartframe.fingerprint"; run
check "update: when the update fails, it still refuses (exit 78)" bash -c "[ \$(cat '$W/rc') = 78 ] && grep -q REFUSING '$S/launch.log'"
rm -f "$W/setup-fails"; echo kitA > "$W/home/bin/kartframe.fingerprint"; sleep 1
mkdir -p "$W/home/mods/deluxe-x/bin"
printf '#!/bin/bash\nmkdir -p "$KARTFRAME_HOME/UserData/Logs/run1"; echo "pack deluxe-x $(cat "$(dirname "$0")/v" 2>/dev/null)" > "$KARTFRAME_HOME/UserData/Logs/run1/console.log"\n' > "$W/home/mods/deluxe-x/bin/kartframe"
chmod +x "$W/home/mods/deluxe-x/bin/kartframe"; echo deluxe-x > "$W/home/mods/selected"
echo kitB > "$W/home/mods/deluxe-x/bin/kartframe.fingerprint"; echo relink > "$W/plan"; : > "$W/setup-calls.log"; run
check "update: a pack that needs a relink is relinked and started" bash -c "[ $(sc '--profile deluxe-x') = 1 ] && grep -q 'relinked deluxe-x' '$S/launch.log' && grep -q 'pack deluxe-x' '$S/game.log'"
sleep 1
echo kitB > "$W/home/mods/deluxe-x/bin/kartframe.fingerprint"; printf 'full the translated code read ppc_runtime.h\n' > "$W/plan"; : > "$W/setup-calls.log"; run
sleep 1
check "update: a pack that needs a full build gives way to the base game" bash -c "[ \$(cat '$W/rc') = 0 ] && [ $(sc '--profile') = 0 ] && ! grep -q 'pack deluxe-x' '$S/game.log' && grep -q 'starting the base game, its rebuild runs on the Mods page' '$S/launch.log'"
check "update: and its rebuild starts as a Mods job, with the game's build policy" has "$KARTFRAME_HOME/helper-calls.log" "^helper: rebuild deluxe-x running=1$"
echo "the build failed" > "$W/home/mods/deluxe-x/error"; : > "$KARTFRAME_HOME/helper-calls.log"; run; sleep 1
check "update: not started again after a failed job" bash -c "! grep -q 'rebuild' '$KARTFRAME_HOME/helper-calls.log' && grep -q 'its last job failed' '$S/launch.log'"
rm -f "$W/home/mods/deluxe-x/error"; sleep 1
# a build that finished while its game ran waits in bin.next: setup.sh commit swaps it in at the start
cp -a "$W/home/mods/deluxe-x/bin" "$W/home/mods/deluxe-x/bin.next"; echo kitA > "$W/home/mods/deluxe-x/bin.next/kartframe.fingerprint"
echo new > "$W/home/mods/deluxe-x/bin.next/v"; : > "$W/home/mods/deluxe-x/bin.next/kartframe.build.txt"; : > "$W/setup-calls.log"; run
check "bin.next: the waiting pack build takes over and starts" bash -c "[ $(sc 'commit --profile deluxe-x') = 1 ] && grep -q 'pack deluxe-x new' '$S/game.log' && grep -q 'was waiting: now in bin' '$S/launch.log'"
rm -rf "$W/app/setup.sh" "$W/app/kit" "$W/home/mods" "$W/plan" "$W/setup-calls.log" "$KARTFRAME_HOME/helper-calls.log"
sleep 1
# not a library launch
run SteamAppId=; check "no SteamAppId: settings skipped, game still runs" has "$KARTFRAME_HOME/sessions/latest/launch.log" "no SteamAppId"
echo
[ $fails = 0 ] && echo "all passed" || { echo "$fails failed"; exit 1; }
