#!/bin/bash
# Test for Report a problem through kartframe.sh, with the game's own code (mkw_problem_report_tests game
# MODE stands in for the game and runs the page's flow): nothing reaches the Sentry stand-in on 127.0.0.1
# until Send report; what arrives is masked; a send that fails is kept and goes on the next try; an answer
# left by an interrupted run is not sent at the next start; without a DSN there is no Send report. Then the
# game's masking is compared with collect-logs.sh's on the same log. Touches nothing real: a scratch
# KARTFRAME_HOME, HOME and cache, a fake DSN on 127.0.0.1, no Steam, no SteamVR.
#   frame/test-wrapper-problem-report.sh BUILD_DIR [SCRATCH_DIR]
#     BUILD_DIR     a runtime build with mkw_problem_report_tests
#     SCRATCH_DIR   default ~/.cache/kf-test-wrapper-problem, emptied first
HERE=$(cd "$(dirname "$0")" && pwd)
TESTS=$(cd "${1:?usage: $0 BUILD_DIR [SCRATCH_DIR]}" && pwd)/mkw_problem_report_tests
[ -x "$TESTS" ] || { echo "no $TESTS (ninja mkw_problem_report_tests)"; exit 2; }
T=${2:-$HOME/.cache/kf-test-wrapper-problem}
[ ! -e "$T" ] || [ "$T" = "$HOME/.cache/kf-test-wrapper-problem" ] || [ -f "$T/.kf-test-scratch" ] || { echo "$T is not this test's scratch dir (no .kf-test-scratch); refusing to empty it" >&2; exit 2; }
rm -rf "$T"; mkdir -p "$T/home" "$T/cache" "$T/sentry"; : > "$T/.kf-test-scratch"
fails=0
ok() { echo "ok   $*"; }
bad() { echo "FAIL $*"; fails=$((fails + 1)); }
check() { local d=$1; shift; if "$@"; then ok "$d"; else bad "$d"; fi; }

HOST=$(hostname 2> /dev/null || true)
# The session's log, with what the masking has to catch (and this machine's name, which it must too).
cat > "$T/console.log" << EOF
[runtime] KartFrame up on $HOST
  Device: Adreno (TM) 830
  Driver: Turnip Mesa 25.2
[net] peer 203.0.113.17 via fe80::1c2b:3a4d:5e6f:7a8b mac aa:bb:cc:01:9a:7e
[net] SSID: "KartHouse 5G" serial_number=R3CN90ABCDE
[steam] user 76561198012345678 in /home/someone/.steam/steam/userdata/4242/config
[mail] kart.fan@example.com, id 123e4567-e89b-12d3-a456-426614174000
[systemd] Hostname set to <kartfan-frame>
[runtime] local 127.0.0.1 kept
EOF

# The game: the test binary in the game's place (exec keeps the pid the wrapper watches).
cat > "$T/game" << EOF
#!/bin/bash
exec "$TESTS" game "\$FAKE_GAME_MODE"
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
DEAD="http://publickey@127.0.0.1:1/42" # nothing listens: the send fails

KFH=$T/kfhome; mkdir -p "$KFH"
# run MODE [DSN]: one wrapper run in the foreground
run() {
    rm -f "$KFH/game-out.txt"
    ( cd "$T" && exec env -u SteamAppId -u KARTFRAME_SENTRY_DSN HOME="$T/home" XDG_CACHE_HOME="$T/cache" \
        KARTFRAME_HOME="$KFH" KARTFRAME_EXE="$T/game" FAKE_GAME_MODE="$1" FAKE_CONSOLE="$T/console.log" \
        ${2:+KARTFRAME_SENTRY_DSN=$2} KARTFRAME_VRTIMING=0 KARTFRAME_THERMLOG=0 KARTFRAME_VRCMD=/nonexistent \
        timeout 120 bash "$HERE/kartframe.sh" ) >> "$T/wrapper.out" 2>&1
}
PR=$KFH/problem-report
sent() { ls "$T/sentry" | wc -l; }
saw() { grep -q "$1" "$KFH/game-out.txt"; }
unmasked() { grep -aqE "203\.0\.113\.17|fe80::1c2b|aa:bb:cc:01|KartHouse|R3CN90ABCDE|76561198012345678|someone|kart\.fan@|123e4567|userdata/4242" "$@" ||
    { [ ${#HOST} -ge 3 ] && grep -aqw -- "$HOST" "$@"; }; }

echo "== 1: Report a problem, See what's sent, Cancel =="
run look "$DSN"
check "the report was made" saw "ready 1"
check "Send report offered (a DSN)" saw "sendable 1"
check "See what's sent has the game's log" grep -q "Adreno (TM) 830" "$KFH/game-whats-sent.txt"
check "See what's sent is masked" bash -c "$(declare -f unmasked); ! HOST='$HOST' unmasked '$KFH/game-whats-sent.txt'"
check "nothing reached the stand-in" test "$(sent)" = 0
check "Cancel removed the report" test ! -e "$PR"
check "the launch log never shows the DSN" bash -c "! grep -rq publickey '$KFH/sessions'"

echo "== 2: Report a problem, then the game quits with the page open =="
run keep "$DSN"
check "nothing reached the stand-in" test "$(sent)" = 0
check "no answer was written" test ! -e "$PR/answer" -a ! -e "$PR/result"

echo "== 3: Send report while Sentry can't be reached =="
run send "$DEAD"
check "the game was told it failed" saw "outcome failed"
check "nothing reached the stand-in" test "$(sent)" = 0
check "the report is kept" test -s "$PR/whats-sent.txt" -a -s "$PR/event.json"
check "marked failed for another try" grep -q '^failed' "$PR/result"

echo "== 4: the next run, Send report again =="
run send "$DSN"
check "the kept report was offered" saw "kept 1"
check "the game was told it was sent" saw "outcome sent [0-9a-f]"
check "exactly one request reached the stand-in" test "$(sent)" = 1
check "it is a Sentry envelope for project 42" grep -q '^/api/42/envelope/' "$T/sentry/0.req"
check "it holds the event, tagged problem" grep -q '"kind": *"problem"' "$T/sentry/0.req"
check "and the logs, masked" grep -q '\[net\] peer <ip> via <ipv6> mac <mac>' "$T/sentry/0.req"
check "nothing unmasked in what was sent" bash -c "$(declare -f unmasked); ! HOST='$HOST' unmasked '$T/sentry/0.req'"
check "the event asks Sentry for no IP" grep -q '"infer_ip": *"never"' "$T/sentry/0.req"
check "the report is removed after sending" test ! -e "$PR/whats-sent.txt"

echo "== 5: an answer left by an interrupted run =="
run keep "$DSN"
echo send > "$PR/answer"
run look "$DSN"
check "not sent at the start" test "$(sent)" = 1
check "offered again instead" saw "kept 1"

echo "== 6: no DSN =="
run send ""
check "no Send report" saw "sendable 0"
check "nothing sent" saw "outcome not-offered"
check "nothing reached the stand-in" test "$(sent)" = 1

echo "== 7: the game masks as collect-logs.sh does =="
P=$T/parity; mkdir -p "$P/kf/sessions/s1" "$P/out"
cp "$T/console.log" "$P/kf/sessions/s1/game.log"; ln -s s1 "$P/kf/sessions/latest"
env HOME="$T/home" KARTFRAME_HOME="$P/kf" KARTFRAME_LOG_DIR="$P/out" bash "$HERE/collect-logs.sh" > "$P/collect.out" 2>&1
tar -xzf "$P"/out/kartframe-logs-*.tar.gz -C "$P/out" 2> /dev/null
"$TESTS" mask "$T/console.log" > "$P/game-masked.log"
check "the same masked log" diff "$P/game-masked.log" "$P"/out/kartframe-logs-*/game.log

[ "$fails" = 0 ] || { echo "--- wrapper output"; tail -40 "$T/wrapper.out"; }
echo "$fails failure(s)"
[ "$fails" = 0 ]
