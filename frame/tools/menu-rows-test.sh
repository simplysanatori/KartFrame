#!/bin/bash
# Checks that each row of the settings menu reads and writes its own config key.
#
#   frame/tools/menu-rows-test.sh [--game DIR] [--update]
#
# Runs the game in a short mock session (frame/tools/mockrun.sh, so Xvfb and the mock build as
# there) with KARTFRAME_MENU_ROW_TEST set. The game then sets each row to another value and back,
# reads Config.toml after each change and writes "Tab / Row: changed keys" per row, with
# READ-FAIL (the row does not show what it set) or RESTORE-FAIL (the old value did not come back).
# The list is compared with runtime/tests/md3_menu_rows.txt; --update rewrites that file.
# Environment as mockrun.sh (KF_BUILD, KF_MOCKRUN_HOME, ...).
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../.." && pwd)
GOLDEN=$REPO/runtime/tests/md3_menu_rows.txt
UPDATE=0; ARGS=()
while [ $# -gt 0 ]; do
  case $1 in
    --update) UPDATE=1 ;;
    --game) ARGS+=(--game "$2"); shift ;;
    *) echo "unknown argument $1" >&2; exit 2 ;;
  esac
  shift
done
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
# The mock's eye gaze and KARTFRAME_FDM_DRYRUN make the eye-tracked foveation rows usable without density maps.
# The Mods tab reads $KARTFRAME_HOME/mods/status.toml: the bundled catalogue, nothing installed.
export KARTFRAME_HOME=$OUT/home
mkdir -p "$KARTFRAME_HOME"
KARTFRAME_MODS_OFFLINE=1 KARTFRAME_MODS_CATALOG=$REPO/frame/mods/catalog.json "${KF_BUILD:-$REPO/build-linux}/kartframe-mods" status --write >/dev/null
KARTFRAME_MENU_ROW_TEST=$OUT/rows.txt MOCK_XR_PROFILE=${MOCK_XR_PROFILE:-/interaction_profiles/valve/frame_controller} \
  MOCK_XR_GAZE=${MOCK_XR_GAZE:-0,0} KARTFRAME_FDM_DRYRUN=${KARTFRAME_FDM_DRYRUN:-1} \
  bash "$HERE/mockrun.sh" --seconds 14 "${ARGS[@]}" >"$OUT/mockrun.txt" 2>&1 || { tail -5 "$OUT/mockrun.txt" >&2; exit 1; }
[ -s "$OUT/rows.txt" ] || { echo "menu-rows-test: the game wrote no row list (did the run reach the menus?)" >&2; exit 1; }
if [ "$UPDATE" = 1 ]; then
  cp "$OUT/rows.txt" "$GOLDEN"
  echo "menu-rows-test: $(wc -l <"$GOLDEN") rows written to $GOLDEN"
  exit 0
fi
if grep -q 'FAIL' "$OUT/rows.txt"; then
  grep 'FAIL' "$OUT/rows.txt" >&2
  echo "menu-rows-test: FAIL" >&2
  exit 1
fi
if ! diff -u "$GOLDEN" "$OUT/rows.txt"; then
  echo "menu-rows-test: FAIL, the rows or their keys changed (--update if that is intended)" >&2
  exit 1
fi
echo "menu-rows-test: ok, $(wc -l <"$OUT/rows.txt") rows"
