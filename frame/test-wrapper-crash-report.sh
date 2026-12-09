#!/bin/bash
# Test for the crash report flow through kartframe.sh: a run that crashes leaves a prepared report; the
# next run is told about it (KARTFRAME_CRASH_DIR) and answers as the in-game question does; Send Report
# sends that one report to a Sentry stand-in on 127.0.0.1, Don't Send deletes it, a clean run prepares
# nothing, and without a DSN there is no Send Report. Touches nothing real: a scratch KARTFRAME_HOME,
# HOME and cache, a fake game, no Steam, no SteamVR, no network beyond 127.0.0.1.
#   frame/test-wrapper-crash-report.sh [SCRATCH_DIR] [CRASH_RECORD]
#     SCRATCH_DIR   default ~/.cache/kf-test-wrapper-crash, emptied first
#     CRASH_RECORD  a real crash_sigsegv.txt (mkw_host_stack_tests DIR writes one); default a canned one
HERE=$(cd "$(dirname "$0")" && pwd)
T=${1:-$HOME/.cache/kf-test-wrapper-crash}
RECORD=${2:-}
[ ! -e "$T" ] || [ "$T" = "$HOME/.cache/kf-test-wrapper-crash" ] || [ -f "$T/.kf-test-scratch" ] || { echo "$T is not this test's scratch dir (no .kf-test-scratch); refusing to empty it" >&2; exit 2; }
rm -rf "$T"; mkdir -p "$T/home" "$T/cache" "$T/sentry"; : > "$T/.kf-test-scratch"
fails=0
ok() { echo "ok   $*"; }
bad() { echo "FAIL $*"; fails=$((fails + 1)); }
check() { local d=$1; shift; if "$@"; then ok "$d"; else bad "$d"; fi; }

if [ -z "$RECORD" ]; then
    RECORD=$T/crash_sigsegv.txt
    cat > "$RECORD" << 'EOF'
[runtime] fatal: sigsegv
[runtime] host stack trace (most recent call first):
  #00 pc 0x5555555551a0 kartframe+0x11a0
  #01 pc 0x555555555230 kartframe+0x1230
[runtime] host images:
  image 0x555555554000 0x3000 0123456789abcdef0123456789abcdef01234567 /home/kartfan/.local/share/KartFrame/bin/kartframe
EOF
fi

# The fake game. FAKE_GAME_MODE: crash (a crash file in its run log, then SIGSEGV), send / dont (answers
# the question as crash_prompt.inl does, then keeps running a moment so the wrapper's watcher acts while
# the game runs), clean (exits 0).
cat > "$T/game" << 'EOF'
#!/bin/bash
STATE=$KARTFRAME_HOME/UserData
echo "crash dir: ${KARTFRAME_CRASH_DIR:-none}" > "$KARTFRAME_HOME/game-saw.txt"
case $FAKE_GAME_MODE in
crash)
    log=$STATE/Logs/20261201-120000_pid$$; mkdir -p "$log"
    cp "$FAKE_RECORD" "$log/crash_sigsegv.txt"
    echo "[runtime] Signal 11 (fault address 0x8)"
    kill -SEGV $$ ;;
send | dont)
    if [ -n "$KARTFRAME_CRASH_DIR" ] && [ -f "$KARTFRAME_CRASH_DIR/whats-sent.txt" ]; then
        echo "$FAKE_GAME_MODE" > "$KARTFRAME_CRASH_DIR/answer.tmp" && mv "$KARTFRAME_CRASH_DIR/answer.tmp" "$KARTFRAME_CRASH_DIR/answer"
    fi
    sleep 3 ;;
esac
exit 0
EOF
chmod +x "$T/game"

# The Sentry stand-in: one file per request received.
cat > "$T/sentry.py" << 'EOF'
import http.server, os, sys
out = sys.argv[1]
class H(http.server.BaseHTTPRequestHandler):
    def do_POST(self):
        body = self.rfile.read(int(self.headers.get("Content-Length", 0)))
        n = len(os.listdir(out))
        with open(os.path.join(out, f"{n}.req"), "wb") as f:
            f.write(self.path.encode() + b"\n" + body)
        self.send_response(200); self.send_header("Content-Type", "application/json"); self.end_headers()
        self.wfile.write(b'{"id":"00000000000000000000000000000000"}')
    def log_message(self, *a): pass
s = http.server.HTTPServer(("127.0.0.1", 0), H)
with open(os.path.join(os.path.dirname(out), "sentry.port"), "w") as f: f.write(str(s.server_port))
s.serve_forever()
EOF
python3 -I "$T/sentry.py" "$T/sentry" &
SENTRY_PID=$!
trap 'kill $SENTRY_PID 2> /dev/null' EXIT
for _ in $(seq 50); do [ -s "$T/sentry.port" ] && break; sleep 0.1; done
DSN="http://publickey@127.0.0.1:$(cat "$T/sentry.port")/42"

KFH=$T/kfhome; mkdir -p "$KFH"
# run MODE [DSN]: one wrapper run in the foreground
run() {
    ( cd "$T" && exec env -u SteamAppId -u KARTFRAME_SENTRY_DSN HOME="$T/home" XDG_CACHE_HOME="$T/cache" \
        KARTFRAME_HOME="$KFH" KARTFRAME_EXE="$T/game" FAKE_GAME_MODE="$1" FAKE_RECORD="$RECORD" \
        ${2:+KARTFRAME_SENTRY_DSN=$2} KARTFRAME_VRTIMING=0 KARTFRAME_THERMLOG=0 KARTFRAME_VRCMD=/nonexistent \
        timeout 60 bash "$HERE/kartframe.sh" ) >> "$T/wrapper.out" 2>&1
}
CR=$KFH/crash-report
sent() { ls "$T/sentry" | wc -l; }
LOG() { cat "$KFH/sessions/latest/launch.log"; }

echo "== 1: a clean run prepares nothing =="
run clean "$DSN"
check "no crash report" test ! -e "$CR"

echo "== 2: a crash, with a DSN =="
run crash "$DSN"
check "report prepared (whats-sent.txt)" test -s "$CR/whats-sent.txt"
check "Send Report offered (sendable)" test -e "$CR/sendable"
check "summary names SIGSEGV" grep -q SIGSEGV "$CR/summary.txt"
check "the record's stack is in event.json" grep -q '"frames"' "$CR/event.json"
check "home folders scrubbed from what is sent" bash -c "! grep -rqE '/home/[^<]' '$CR'"
check "the image's build id is in event.json (debug_meta)" grep -q '"debug_id"' "$CR/event.json"
check "nothing sent yet" test "$(sent)" = 0

echo "== 3: next start, the player chooses Send Report =="
run send "$DSN"
check "the game was told about the report" grep -q "crash dir: $CR" "$KFH/game-saw.txt"
check "exactly one request reached the stand-in" test "$(sent)" = 1
check "it is a Sentry envelope for project 42" grep -q '^/api/42/envelope/' "$T/sentry/0.req"
check "the envelope holds the event" grep -q '"event_id"' "$T/sentry/0.req"
check "report removed after sending" test ! -e "$CR"

echo "== 4: a crash, then Don't Send =="
run crash "$DSN"
check "report prepared" test -s "$CR/whats-sent.txt"
run dont "$DSN"
check "nothing more sent" test "$(sent)" = 1
check "report deleted" test ! -e "$CR"
check "log says not sent" grep -q "not sent (Don't Send)" "$KFH/sessions/latest/launch.log"

echo "== 5: a crash without a DSN =="
run crash ""
check "report prepared" test -s "$CR/whats-sent.txt"
check "no Send Report (no sendable)" test ! -e "$CR/sendable"
run clean ""
check "an unanswered report waits; nothing sent" test "$(sent)" = 1 -a -s "$CR/whats-sent.txt"

[ "$fails" = 0 ] || { echo "--- wrapper output"; tail -40 "$T/wrapper.out"; }
echo "$fails failure(s)"
[ "$fails" = 0 ]
