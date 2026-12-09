#!/bin/bash
# The built-in updater end to end on the desktop: the real kartframe-mods, install.sh and kartframe.sh, a local
# server standing in for GitHub's API and download host (tools/fake-github.py), toy releases in release.sh's shape
# (a tarball with no top folder, its .sha256 beside it) with the toy kits of test-kit-lib.sh.
#
#   KF_MODS_TOOL=<build>/kartframe-mods frame/test-app-update.sh [work dir]
#
# 1.1.0 is installed with the base game and a pack (deluxe-x) built. Then:
#   - the check: finds 1.2.0 with one request; the once-a-day rule; GitHub's rate limit; no connection; an older
#     release, the same version, a draft, a pre-release and no release at all are never offered;
#   - installs that fail and change nothing: not enough free space, a download cut short, a wrong checksum;
#   - the update while the pack runs, as Steam starts it: the job downloads, checks, unpacks and runs 1.2.0's
#     install.sh (no Steam step) at the game-running build policy, the progress line only goes up and covers every
#     step; the pack then asks for the restart (exit 75, as Restart now does) and the wrapper starts 1.2.0's
#     kartframe.sh, which runs the pack built for 1.2.0's kit; the base game starts too; no terminal step;
#   - a release whose install.sh fails: the program folder is put back (still 1.2.0);
#   - an update cut off while install.sh ran: the next start puts the snapshot back;
#   - install.sh of an older release (an old FrameDrop zip) changes nothing, and FrameDrop's run.sh still starts
#     the newer one.
set -u
REPO=$(cd "$(dirname "$0")/.." && pwd)
W=${1:-$(mktemp -d /tmp/kf-update-XXXXXX)}
[ ! -e "$W" ] || [ -z "$(ls -A "$W")" ] || [ -f "$W/.kf-test-scratch" ] || { echo "$W is not this test's scratch dir (no .kf-test-scratch); refusing to empty it" >&2; exit 2; }
rm -rf "$W"; mkdir -p "$W"; W=$(cd "$W" && pwd); : > "$W/.kf-test-scratch"
fails=0
check() { local name=$1; shift; if "$@" > /dev/null 2>&1; then echo "ok   $name"; else echo "FAIL $name"; fails=$((fails + 1)); fi; }
has() { grep -qE -- "$2" "$1"; }

TOOL=${KF_MODS_TOOL:-}
[ -n "$TOOL" ] && [ -x "$TOOL" ] || { echo "skip: set KF_MODS_TOOL to a built kartframe-mods"; exit 0; }
. "$REPO/frame/test-kit-lib.sh"
APP=$W/app KFH=$W/kfhome XDG=$W/xdg SRV=$W/srv
mkdir -p "$KFH" "$XDG/cache" "$W/userhome" "$SRV/files"

# The fake GitHub, and the helper pointed at it (the wrapper's own check too).
python3 -I "$REPO/frame/tools/fake-github.py" "$SRV" "$W/port" &
SERVER=$!
trap 'kill $SERVER 2> /dev/null' EXIT
for ((i = 0; i < 100; i++)); do [ -s "$W/port" ] && break; sleep 0.1; done
PORT=$(cat "$W/port")
ORIGIN=http://127.0.0.1:$PORT
export KARTFRAME_MODS_TEST_ORIGIN=$ORIGIN KARTFRAME_UPDATE_API=$ORIGIN/repos/simplysanatori/KartFrame/releases/latest
upd() { env HOME="$W/userhome" KARTFRAME_HOME="$KFH" KARTFRAME_APP="$APP" "$APP/kit/bin/kartframe-mods" app-update "$@"; }
status_of() { sed -n "s/^$1 = //p" "$KFH/update/status.toml" | tr -d '"'; }
requests() { grep -c 'releases/latest' "$SRV/requests.log" 2> /dev/null || echo 0; }
wait_update() { local i; for ((i = 0; i < 1800; i++)); do [ -e "$KFH/update/job.json" ] || return 0; sleep 0.1; done; return 1; }
version() { cat "$APP/VERSION"; }
left_over() { ls -A "$KFH/update" | grep -qE '^(download|stage|app-before|app-failed|installing|job.json)$'; }

# A toolchain the tarball can carry: small scripts that run the host's tools (release.sh refuses links out of the
# release, and so does the updater's unpacker).
wrap_toolchain() {
    local t
    for t in clang clang++ ld.lld ninja cmake; do
        rm -f "$1/toolchain/bin/$t"
        printf '#!/bin/sh\nexec %s "$@"\n' "$(command -v $t)" > "$1/toolchain/bin/$t"
        chmod 755 "$1/toolchain/bin/$t"
    done
}
# publish <release dir> <version> [draft] [prerelease]: the tarball as release.sh packs it, its .sha256, and
# GitHub's answer for releases/latest naming both. SIZE= overrides the size the answer gives.
publish() {
    local R=$1 V=$2 name=kartframe-$2-linux-arm64.tar.gz size
    mkdir -p "$SRV/files/v$V"
    (cd "$R" && find . -mindepth 1 -printf '%P\n' | LC_ALL=C sort |
        tar --no-recursion --owner=0 --group=0 --numeric-owner --mtime='2026-01-01 00:00Z' -czf "$SRV/files/v$V/$name" -T -)
    (cd "$SRV/files/v$V" && sha256sum "$name" > "$name.sha256")
    size=$(stat -c %s "$SRV/files/v$V/$name")
    printf '{"tag_name": "v%s", "draft": %s, "prerelease": %s, "html_url": "https://github.com/simplysanatori/KartFrame/releases/tag/v%s",\n "assets": [\n  {"name": "%s", "size": %s, "browser_download_url": "%s/download/v%s/%s"},\n  {"name": "%s.sha256", "size": 100, "browser_download_url": "%s/download/v%s/%s.sha256"}]}\n' \
        "$V" "${3:-false}" "${4:-false}" "$V" "$name" "${SIZE:-$size}" "$ORIGIN" "$V" "$name" "$name" "$ORIGIN" "$V" "$name" > "$SRV/latest.json"
}

# ---- 1.1.0 installed, the base game and deluxe-x built (as in test-relink.sh's part 2)
release "$W/rel1" 2 r1 1.1.0 > /dev/null; wrap_toolchain "$W/rel1"
install_release "$W/rel1" > "$W/install-1.log" 2>&1
mkdir -p "$KFH/game"; : > "$KFH/game/main.dol"; : > "$KFH/game/StaticR.rel"; echo game_id=RMCP01 > "$KFH/game/.complete"
mkdir -p "$KFH/mods/deluxe-x/sd"; echo pul > "$KFH/mods/deluxe-x/sd/Code.pul"
printf 'id: deluxe-x\ncode_pul: sd/Code.pul\n' > "$KFH/mods/deluxe-x/profile.yml"
echo '{"id": "deluxe-x", "name": "Mario Kart Wii Deluxe", "edition": "purple", "version": "10.0"}' > "$KFH/mods/deluxe-x/state.json"
APPS "$W/no-disc.iso" > "$W/v1-base.log" 2>&1 && APPS --profile deluxe-x > "$W/v1-pack.log" 2>&1
echo deluxe-x > "$KFH/mods/selected"
check "1.1.0: installed, base game and pack built" \
    bash -c "[ \"\$(cat '$APP/VERSION')\" = 1.1.0 ] && [ \"\$('$KFH/bin/kartframe')\" = 'r1 72 7 0' ] && [ \"\$('$KFH/mods/deluxe-x/bin/kartframe')\" = 'r1 72 70 3' ]"

# ---- the check
release "$W/rel2" 2 r2 1.2.0 > /dev/null; wrap_toolchain "$W/rel2"
publish "$W/rel2" 1.2.0
cp "$SRV/latest.json" "$W/latest-1.2.0.json"
check "check: finds 1.2.0" upd check
check "check: status says 1.2.0, its size, available" \
    bash -c "grep -qx 'latest = \"1.2.0\"' '$KFH/update/status.toml' && grep -qx 'available = true' '$KFH/update/status.toml' && grep -qE '^size = [1-9]' '$KFH/update/status.toml'"
check "check: one GET of releases/latest, with a User-Agent" \
    bash -c "[ \$(grep -c . '$SRV/requests.log') = 1 ] && grep -qE '^/repos/simplysanatori/KartFrame/releases/latest .+' '$SRV/requests.log'"
n=$(requests); upd check --if-due > /dev/null 2>&1
check "check --if-due: not again the same day" test "$(requests)" = "$n"
KARTFRAME_UPDATE_NOW=$(( $(date +%s) + 90000 )) upd check --if-due > /dev/null 2>&1
check "check --if-due: again a day later" test "$(requests)" = "$((n + 1))"
touch "$SRV/ratelimit"; upd check > /dev/null 2>&1; rc=$?; rm -f "$SRV/ratelimit"
check "rate limit: the check fails, says so, keeps the release it knew" \
    bash -c "[ $rc = 1 ] && grep -q 'limit for update checks' '$KFH/update/status.toml' && grep -qx 'latest = \"1.2.0\"' '$KFH/update/status.toml'"
KARTFRAME_UPDATE_API=http://127.0.0.1:1/repos/simplysanatori/KartFrame/releases/latest KARTFRAME_MODS_TEST_ORIGIN=http://127.0.0.1:1 \
    upd check > /dev/null 2>&1
check "no connection: said so" has "$KFH/update/status.toml" 'no connection to GitHub'
upd check > /dev/null 2>&1
check "the next good answer clears it" test -z "$(status_of check_error)"
publish "$W/rel1" 1.0.0; upd check > /dev/null 2>&1
check "an older release is never offered" test -z "$(status_of latest)"
publish "$W/rel1" 1.1.0; upd check > /dev/null 2>&1
check "the same version is never offered" test -z "$(status_of latest)"
publish "$W/rel2" 1.2.0 true; upd check > /dev/null 2>&1
check "a draft is never offered" test -z "$(status_of latest)"
publish "$W/rel2" 1.2.0 false true; upd check > /dev/null 2>&1
check "a pre-release is never offered" test -z "$(status_of latest)"
rm -f "$SRV/latest.json"; upd check > /dev/null 2>&1
check "no release at all: nothing offered, no error" bash -c "[ -z \"\$(sed -n 's/^latest = \"\\(.*\\)\"\$/\\1/p' '$KFH/update/status.toml')\" ] && grep -qx 'check_error = \"\"' '$KFH/update/status.toml'"
upd install > /dev/null 2>&1
check "install with nothing newer: refused" bash -c "[ ! -e '$KFH/update/job.json' ] && [ \"\$(cat '$APP/VERSION')\" = 1.1.0 ]"

# ---- installs that fail and change nothing
fails_cleanly() {  # <what the error says>
    wait_update && grep -q -- "$1" "$KFH/update/error" && [ "$(version)" = 1.1.0 ] && ! left_over &&
        [ "$("$KFH/mods/deluxe-x/bin/kartframe")" = 'r1 72 70 3' ]
}
SIZE=$((1 << 50)) publish "$W/rel2" 1.2.0; upd check > /dev/null 2>&1; upd install > /dev/null 2>&1
check "not enough free space: refused before the download" fails_cleanly 'Not enough free space'
check "not enough free space: nothing downloaded" bash -c "! grep -q '/download/' '$SRV/requests.log'"
publish "$W/rel2" 1.2.0; upd check > /dev/null 2>&1
touch "$SRV/cut"; upd install > /dev/null 2>&1
check "a download cut short: fails, nothing kept" fails_cleanly 'The download failed'
rm -f "$SRV/cut"
good=$(cat "$SRV/files/v1.2.0/kartframe-1.2.0-linux-arm64.tar.gz.sha256")
echo "$(printf '%064d' 0)  kartframe-1.2.0-linux-arm64.tar.gz" > "$SRV/files/v1.2.0/kartframe-1.2.0-linux-arm64.tar.gz.sha256"
upd install > /dev/null 2>&1
check "a wrong checksum: fails, nothing kept" fails_cleanly 'does not match its checksum'
echo "$good" > "$SRV/files/v1.2.0/kartframe-1.2.0-linux-arm64.tar.gz.sha256"
check "the error shows in the status" bash -c "grep -q 'does not match' '$KFH/update/status.toml'"

# ---- a slow download: job.json names the worker, a second Update and a lost starter change nothing, Cancel
touch "$SRV/slow"
upd install > /dev/null 2>&1
for ((i = 0; i < 100; i++)); do grep -q '^[0-9]* download ' "$KFH/update/progress" 2> /dev/null && break; sleep 0.1; done
sleep 0.5
JPID=$(sed -n 's/.*"pid": *\([0-9]*\).*/\1/p' "$KFH/update/job.json")
if [ -x /usr/bin/systemd-run ]; then
    check "slow: job.json names the job in its systemd scope" bash -c "tr '\0' ' ' < /proc/$JPID/cmdline | grep -q -- '--scoped'"
fi
upd install > /dev/null 2>&1; rc=$?
check "slow: a second Update is refused (exit 3) and leaves no error" bash -c "[ $rc = 3 ] && [ ! -e '$KFH/update/error' ] && [ -d '$KFH/update/download' ]"
STARTER=$(awk '/^PPid:/ { print $2 }' "/proc/$JPID/status")
[ "$(cat "/proc/$STARTER/comm" 2> /dev/null)" = kartframe-mods ] && kill -9 "$STARTER"
sleep 0.3
check "slow: the job still runs without the process that started it" kill -0 "$JPID"
upd cancel > /dev/null 2>&1
check "slow: Cancel stops it and cleans up" bash -c "{ [ ! -d /proc/$JPID ] || grep -q ') [ZX] ' /proc/$JPID/stat; } && [ ! -e '$KFH/update/job.json' ] && [ ! -e '$KFH/update/download' ] && grep -q '^0 cancelled' '$KFH/update/progress' && [ \"\$(cat '$APP/VERSION')\" = 1.1.0 ]"
rm -f "$SRV/slow"

# ---- the update while the pack runs, started from Steam's shortcut through the 1.1.0 wrapper
rm -f "$SRV/requests.log"
: > "$KFH/update/job.log"
: > "$W/restart-once"; : > "$W/game-hold"   # the game runs until game-hold goes (Restart now), then asks once
L=$((L + 1)); LRUN=$L
(
    export KF_TEST_WAIT_GONE=$W/game-hold KF_TEST_RESTART_ONCE=$W/restart-once
    env HOME="$W/userhome" XDG_CACHE_HOME="$XDG/cache" KARTFRAME_HOME="$KFH" KARTFRAME_THERMLOG=0 KARTFRAME_VRTIMING=0 \
        KARTFRAME_CORES=keep KARTFRAME_CRASH_PY=/nonexistent KARTFRAME_REPORT_PY=/nonexistent KARTFRAME_MODS_OFFLINE=1 \
        bash "$APP/kartframe.sh" "$KFH/bin/kartframe" > /dev/null 2>&1
    echo $? > "$W/launch-$LRUN.rc"
) &
WRAPPER=$!
for ((i = 0; i < 100; i++)); do pgrep -x kartframe > /dev/null && break; sleep 0.1; done
: > "$W/progress.seen"
( while :; do cat "$KFH/update/progress" 2> /dev/null >> "$W/progress.seen"; sleep 0.05; done ) &
SAMPLER=$!
upd install > "$W/install-cmd.log" 2>&1
check "update: the job starts while the game runs" bash -c "pgrep -x kartframe && [ -e '$KFH/update/job.json' ]"
wait_update
kill $SAMPLER 2> /dev/null; wait $SAMPLER 2> /dev/null
check "update: 1.2.0 is installed, nothing left behind" bash -c "[ \"\$(cat '$APP/VERSION')\" = 1.2.0 ] && [ ! -s '$KFH/update/error' ]"
check "update: no download, stage, snapshot or marker left" bash -c "! ls -A '$KFH/update' | grep -qE '^(download|stage|app-before|app-failed|installing|job.json)\$'"
check "update: install.sh ran without the Steam step" has "$KFH/update/install.log" 'KARTFRAME_SKIP_STEAM set: no Steam shortcut'
check "update: install.sh recorded the old trees and relinked both" \
    bash -c "grep -q 'setup.sh refresh' '$KFH/update/install.log' && [ \$(grep -c 'compiled code: the translated code is kept' '$KFH/update/install.log') = 2 ]"
check "update: at the game-running build policy" has "$KFH/update/install.log" 'the game is running'
check "update: the pack's new build waits in bin.next while it runs" test -f "$KFH/mods/deluxe-x/bin.next/kartframe.build.txt"
check "update: the job went through download, check, unpack and install, and ended at 100" \
    bash -c "for s in download verify unpack install ready; do grep -q \"^app-update: \$s \" '$KFH/update/job.log' || exit 1; done; grep -q '^100 ready' '$KFH/update/progress'"
check "update: the progress line showed install.sh's refresh (setup.sh's compile lines, 65-99 %)" \
    bash -c "awk '\$2 == \"compile\" && \$1 >= 65 && \$1 <= 99 { n++ } END { exit !n }' '$W/progress.seen'"
check "update: the progress line never goes back" \
    bash -c "awk '{ if (\$1 + 0 < last) bad = 1; last = \$1 + 0 } END { exit bad }' '$W/progress.seen'"
check "update: the download went to the asset's own address" bash -c "grep -q '^/download/v1.2.0/kartframe-1.2.0-linux-arm64.tar.gz ' '$SRV/requests.log'"
check "update: the game is still the one that was running" pgrep -x kartframe
rm -f "$W/game-hold"   # Restart now
wait $WRAPPER
s=$(readlink -f "$KFH/sessions/latest")
cp "$s/launch.log" "$W/launch-$LRUN.launch"; cp "$s/stdout.log" "$W/launch-$LRUN.stdout" 2> /dev/null || : > "$W/launch-$LRUN.stdout"
check "restart: the game asked for it (75), the wrapper started again" bash -c "grep -rq 'the game asked to restart' '$KFH/sessions'"
check "restart: the new session ran 1.2.0's wrapper and swapped the pack's new build in" \
    bash -c "grep -q 'a new build of deluxe-x was waiting: now in bin' '$W/launch-$LRUN.launch' && [ ! -e '$KFH/mods/deluxe-x/bin.next' ]"
check "restart: the pack runs, built for 1.2.0's kit, with no setup work" \
    bash -c "grep -qx 'r2 72 70 3' '$W/launch-$LRUN.stdout' && ! grep -q REFUSING '$W/launch-$LRUN.launch'"
echo base > "$KFH/mods/selected"
launch
check "the base game starts too, built for 1.2.0's kit" has "$W/launch-$L.stdout" '^r2 72 7 0$'
upd status --write
check "after the update: nothing newer offered" test -z "$(status_of latest)"

# ---- a release whose install.sh fails: the program folder goes back to 1.2.0
release "$W/rel3" 2 r3 1.3.0 > /dev/null; wrap_toolchain "$W/rel3"
# (it fails after it has copied 1.3.0's files in)
sed -i '/^# Seed the game/i [ -n "${KF_TEST_BREAK_INSTALL:-}" ] \&\& { echo "install.sh: broken on purpose" >\&2; exit 1; }' "$W/rel3/install.sh"
publish "$W/rel3" 1.3.0; upd check > /dev/null 2>&1
KF_TEST_BREAK_INSTALL=1 upd install > /dev/null 2>&1; wait_update
check "a failed install.sh: put back, still 1.2.0, and said so" \
    bash -c "[ \"\$(cat '$APP/VERSION')\" = 1.2.0 ] && grep -q 'KartFrame is still 1.2.0' '$KFH/update/error' && [ ! -e '$KFH/update/app-before' ]"

# ---- an update cut off while install.sh ran: the next start puts the snapshot back
cp -al "$APP" "$KFH/update/app-before"
printf '1.3.0\n' > "$W/v130"; mv "$W/v130" "$APP/VERSION"
echo 999999 > "$KFH/update/installing"
launch
check "cut off: the start put the program folder back and started it" \
    bash -c "[ \"\$(cat '$APP/VERSION')\" = 1.2.0 ] && grep -q 'the program folder is back to 1.2.0' '$KFH/sessions/'*/launch.log && grep -qx 'r2 72 7 0' '$W/launch-$L.stdout' && [ ! -e '$KFH/update/installing' ]"

# ---- older releases change nothing: install.sh of 1.1.0, and FrameDrop's run.sh with a 1.1.0 zip
install_release "$W/rel1" > "$W/install-old.log" 2>&1; rc=$?
check "install.sh of an older release: nothing changed, exit 0" \
    bash -c "[ $rc = 0 ] && [ \"\$(cat '$APP/VERSION')\" = 1.2.0 ] && grep -q 'an older one: nothing changed' '$W/install-old.log'"
cp -a "$W/rel1" "$W/framedrop"; cp "$REPO/frame/framedrop-run.sh" "$W/framedrop/run.sh"
env HOME="$W/userhome" XDG_STATE_HOME="$W/state" KARTFRAME_HOME="$KFH" KARTFRAME_APP="$APP" FRAMEDROP_RUN_DRY=1 \
    sh "$W/framedrop/run.sh" > "$W/framedrop.log" 2>&1; rc=$?
check "FrameDrop with an older zip: still 1.2.0, and it starts that" \
    bash -c "[ $rc = 0 ] && [ \"\$(cat '$APP/VERSION')\" = 1.2.0 ] && grep -q 'would start: $APP/kartframe.sh' '$W/framedrop.log'"

echo
[ $fails = 0 ] && { echo "all passed"; rm -rf "$W"; } || { echo "$fails failed (work dir $W)"; exit 1; }
