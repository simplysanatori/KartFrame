#!/bin/bash
# Installs KartFrame on the Steam Frame: the program into ~/Games/KartFrame/app, the launch wrapper
# and tools beside it, and a non-Steam shortcut in Steam's library (through Steam's own client API,
# so Steam must be running; no editing of shortcuts.vdf behind its back).
#
#   frame/install.sh [options] [kartframe-*-linux-arm64.tar.gz | UNPACKED_RELEASE_DIR | BUILD_DIR]
#   frame/install.sh --dev [BUILD_DIR]     a separate "KartFrame (dev)" shortcut that runs the build
#                                          build's binary into KARTFRAME_HOME/bin (default <repo>/build-linux)
#
#   --name NAME     shortcut name (default "KartFrame Wii", with --dev "KartFrame (dev)"). A shortcut still
#                   named "KartFrame" (1.1.0 and older) is renamed in place, with the same appid and art
#   --art DIR       your own library art instead of the bundled set: p.png (portrait), wide.png, hero.png,
#                   logo.png, icon.png (the bundled KartFrame art is installed when this is not given)
#   --no-art        install no library art
#   --no-models     do not convert the Frame controller models
#   -h, --help
#
# Without a source: the folder this script is in when it is an unpacked release (that is how
# Frametanium runs it), else the newest release tarball in ./release, else <repo>/build-linux.
# A BUILD_DIR is a CMake build directory: kartframe plus the resources next to it.
#
# Environment:
#   KARTFRAME_APP=DIR        where the program goes (default ~/Games/KartFrame/app; dev: app-dev)
#   KARTFRAME_HOME=DIR       data folder (default ~/.local/share/KartFrame); only created here
#   KARTFRAME_SKIP_STEAM=1   no Steam shortcut at all (Steam need not be running)
#   KARTFRAME_STEAM_DIR=DIR  edit the shortcuts.vdf files of this (copied) Steam folder offline
#                            instead of the live one: DIR/userdata/*/config/shortcuts.vdf, grid art
#                            beside it. Used for dry runs; nothing of the real Steam is touched.
#   KARTFRAME_ALLOW_OLDER=1  install a release older than the one installed (otherwise nothing changes)
#   KARTFRAME_INSTALL_MARK=FILE  removed once the program's files are in (the built-in updater's undo marker)
#
# Safe while the game runs (the built-in updater runs it then): every file and folder of the program is
# replaced by a rename, never written over, so the running game, its wrapper and a Mods job keep the files they
# have open. kartframe.sh waits for $APP/.install.lock, which this holds while it copies.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/.." && pwd)
DEV=0; NAME=; OLD_NAME=; ART=; NOART=0; MODELS=1; SRC=
while [ $# -gt 0 ]; do
    case $1 in
        --dev) DEV=1 ;;
        --name) NAME=$2; shift ;;
        --art) ART=$2; shift ;;
        --no-art) NOART=1 ;;
        --no-models) MODELS=0 ;;
        -h | --help) sed -n '2,/^set -e/p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 0 ;;
        -*) echo "unknown option $1" >&2; exit 2 ;;
        *) SRC=$1 ;;
    esac
    shift
done
if [ "$DEV" = 1 ]; then
    NAME=${NAME:-KartFrame (dev)}
    APP=${KARTFRAME_APP:-$HOME/Games/KartFrame/app-dev}
    BUILD=$(cd "${SRC:-$REPO/build-linux}" 2> /dev/null && pwd) || { echo "no build tree at ${SRC:-$REPO/build-linux}" >&2; exit 1; }
    [ -x "$BUILD/kartframe" ] || { echo "no kartframe in $BUILD (build with kfbuild.sh first)" >&2; exit 1; }
else
    [ -n "$NAME" ] || OLD_NAME="KartFrame"   # the shortcut's name up to 1.1.0
    NAME=${NAME:-KartFrame Wii}
    APP=${KARTFRAME_APP:-$HOME/Games/KartFrame/app}
    # Run from an unpacked release (the tarball's own install.sh, e.g. started by Frametanium): install that folder.
    [ -n "$SRC" ] || { [ -f "$HERE/setup.sh" ] && [ -f "$HERE/kartframe.sh" ] && [ -d "$HERE/kit" ] && SRC=$HERE; } || true
    [ -n "$SRC" ] || SRC=$(ls "$REPO"/release/kartframe-*-linux-arm64.tar.gz 2> /dev/null | sort -V | tail -1)
    [ -n "$SRC" ] || { [ -x "$REPO/build-linux/kartframe" ] && SRC=$REPO/build-linux; }
    [ -n "$SRC" ] && [ -e "$SRC" ] || { echo "usage: $0 [--dev] kartframe-*-linux-arm64.tar.gz | BUILD_DIR" >&2; exit 1; }
fi
KFHOME=${KARTFRAME_HOME:-$HOME/.local/share/KartFrame}
EXE=$KFHOME/bin/kartframe
case $NAME in *\'* | *\\*) echo "the shortcut name cannot hold a quote or backslash" >&2; exit 2 ;; esac
STEAM=${KARTFRAME_STEAM_DIR:-$HOME/.local/share/Steam}

if [ -z "$KARTFRAME_SKIP_STEAM" ] && [ -z "$KARTFRAME_STEAM_DIR" ]; then
    curl -s --max-time 3 127.0.0.1:8080/json > /dev/null || {
        echo "Steam's debugging port is not reachable. Make sure Steam is running (on SteamOS it is on by default)." >&2
        exit 1
    }
fi

# Layout (LANE_RULES.md "Install layout"): the app dir holds the wrapper, tools and, from a release
# tarball, kit/ toolchain/ translator/ setup.sh. The game's own files live in $KFHOME: bin/kartframe
# plus its resources, portable.txt, UserData/. A release install does not make bin/ (setup.sh builds
# it from the user's disc); --dev and a build-tree install copy the build's binary there.
mkdir -p "$APP/tools" "$KFHOME/bin"
: > "$KFHOME/portable.txt"

# Never an older release over a newer one (an old FrameDrop zip, a stale tarball): a note, and nothing changes.
release_version() {  # the VERSION of a release folder or tarball, empty when it has none
    if [ -d "$1" ]; then head -n 1 "$1/VERSION" 2> /dev/null | tr -d '\r[:space:]'
    elif [ -f "$1" ]; then tar -xzOf "$1" VERSION 2> /dev/null | head -n 1 | tr -d '\r[:space:]'; fi
    return 0
}
if [ "$DEV" = 0 ] && [ -f "$APP/VERSION" ] && [ "${KARTFRAME_ALLOW_OLDER:-}" != 1 ]; then
    HAVE=$(head -n 1 "$APP/VERSION" | tr -d '\r[:space:]'); NEW=$(release_version "$SRC")
    if [ -n "$HAVE" ] && [ -n "$NEW" ] && [ "$HAVE" != "$NEW" ] && [ "$(printf '%s\n%s\n' "$HAVE" "$NEW" | sort -V | tail -n 1)" = "$HAVE" ]; then
        echo "KartFrame $HAVE is installed in $APP and this release is $NEW, an older one: nothing changed."
        echo "(KARTFRAME_ALLOW_OLDER=1 installs it anyway.)"
        exit 0
    fi
fi

# Held while the program's files are replaced; kartframe.sh waits for it before it starts anything.
if command -v flock > /dev/null; then
    exec {INSTALL_LOCK}> "$APP/.install.lock"
    flock "$INSTALL_LOCK"
fi
# put SRC DEST: DEST replaced by a copy of SRC in one rename (a file the game or its wrapper has open keeps
# its old contents). A folder goes through .NAME.new and .NAME.old beside it, so its swap is two renames.
# link=1: the copy hard-links SRC's files when it can (kit, toolchain, translator: no second 250 MB copy).
put() {
    local src=$1 dest=$2 link=${3:-0} dir name
    dir=$(dirname "$dest"); name=$(basename "$dest")
    rm -rf "${dir:?}/.$name.new" "${dir:?}/.$name.old"
    if [ "$link" = 1 ]; then
        cp -al "$src" "$dir/.$name.new" 2> /dev/null || { rm -rf "${dir:?}/.$name.new"; cp -a "$src" "$dir/.$name.new"; }
    else
        cp -a "$src" "$dir/.$name.new"
    fi
    if [ -d "$dest" ] && [ ! -L "$dest" ]; then
        mv -T "$dest" "$dir/.$name.old"
        mv -T "$dir/.$name.new" "$dest"
        rm -rf "${dir:?}/.$name.old"
    else
        mv -fT "$dir/.$name.new" "$dest"
    fi
}
copy_build() {  # BUILD_DIR: the binary and the resources the game wants beside its executable
    local B=$1 r
    [ -x "$B/kartframe" ] || { echo "no kartframe in $B" >&2; exit 1; }
    cp "$B/kartframe" "$KFHOME/bin/kartframe.new" && mv "$KFHOME/bin/kartframe.new" "$KFHOME/bin/kartframe"   # the game may be running
    for r in dsp_coef.bin initial_pipeline_cache.db wii_bootstrap resources kartframe.fingerprint kartframe-mods; do
        [ -e "$B/$r" ] && { rm -rf "${KFHOME:?}/bin/$r"; cp -r "$B/$r" "$KFHOME/bin/$r"; }
    done
    return 0
}
# An update replaces the kit the game and the packs were built for. Before it does, setup.sh record writes the
# build record of any tree built before records existed (1.1.0 and older), with the old kit and toolchain, so the
# update can relink them instead of compiling everything again (setup.sh refresh, below).
record_old_kit() {
    [ -f "$APP/kit/kit.json" ] && [ -x "$APP/toolchain/bin/clang++" ] && [ -f "$HERE/setup.sh" ] || return 0
    ls -d "$KFHOME"/build/kit-build/obj "$KFHOME"/mods/*/build/kit-build/obj > /dev/null 2>&1 || return 0
    echo "recording what the installed game was built from (setup.sh record)"
    KARTFRAME_HOME=$KFHOME KARTFRAME_KIT=$APP/kit KARTFRAME_TOOLCHAIN=$APP/toolchain KARTFRAME_TRANSLATOR=$APP/translator/Translator.Cli \
        bash "$HERE/setup.sh" record || echo "warning: setup.sh record failed; the update compiles everything again once"
}
if [ "$DEV" = 1 ]; then
    echo "dev install: copying the build in $BUILD to $KFHOME/bin (run again after a rebuild)"
    copy_build "$BUILD"
elif [ -d "$SRC" ] && [ -f "$SRC/setup.sh" ] && [ -d "$SRC/kit" ]; then
    echo "installing the unpacked release in $SRC into $APP"
    if [ "$(readlink -f "$SRC")" != "$(readlink -f "$APP")" ]; then
        record_old_kit
        for e in "$SRC"/*; do
            n=$(basename "$e")
            case $n in
                kit | toolchain | translator) put "$e" "$APP/$n" 1 ;;   # hard-linked when possible
                *) put "$e" "$APP/$n" ;;
            esac
        done
    fi
elif [ -d "$SRC" ]; then
    echo "installing the build in $SRC"
    copy_build "$SRC"
else
    echo "installing $SRC into $APP"
    TOPS=$(tar -tzf "$SRC" | sed 's|^\./||; s|/.*||' | sort -u | wc -l)
    STRIP=0; [ "$TOPS" = 1 ] && [ -z "$(tar -tzf "$SRC" | sed 's|^\./||' | grep -m1 '^kartframe.sh$')" ] && STRIP=1
    record_old_kit
    tar -xzf "$SRC" -C "$APP" --strip-components=$STRIP
fi
# Seed the game's Config.toml if there is none.
mkdir -p "$KFHOME/UserData"
[ -f "$KFHOME/UserData/Config.toml" ] || sed "s|@DVD_ROOT@|$KFHOME/game/DATA|" "$HERE/Config.frame.toml" > "$KFHOME/UserData/Config.toml"
put "$HERE/kartframe.sh" "$APP/kartframe.sh"
put "$HERE/Config.frame.toml" "$APP/Config.frame.toml"
for t in vrtiming.py session-report.py crash-report.py; do put "$HERE/tools/$t" "$APP/tools/$t"; done
mkdir -p "$APP/mods"; put "$HERE/mods/catalog.json" "$APP/mods/catalog.json"; rm -f "$APP/mods/kartframe_mods.py"   # the Mods page's list (its helper is in the kit)
# A development install has no VERSION: crash reports name the commit it was built from instead.
[ -f "$APP/VERSION" ] || git -C "$REPO" rev-parse --short HEAD > "$APP/tools/build-commit" 2> /dev/null || rm -f "$APP/tools/build-commit"
put "$HERE/steam-cef.py" "$APP/tools/steam-cef.py"
chmod +x "$APP/kartframe.sh" "$APP/tools/steam-cef.py"
for f in collect-logs.sh uninstall.sh; do [ -f "$HERE/$f" ] && put "$HERE/$f" "$APP/tools/$f" && chmod +x "$APP/tools/$f"; done
[ -z "${INSTALL_LOCK:-}" ] || exec {INSTALL_LOCK}>&-   # the program is in place; the refresh below may take a while
[ -z "${KARTFRAME_INSTALL_MARK:-}" ] || rm -f "$KARTFRAME_INSTALL_MARK"   # the updater's: no undo past this point

# An update: the game (and the packs) built for the old kit are brought to the new one now, the cheap way where
# they can (setup.sh refresh; a pack that needs a full build is left for the Mods page). Nothing to do on a first
# install (no disc extracted yet) or when nothing changed. The launch wrapper does the same if this is cut short.
if [ "$DEV" = 0 ] && [ -f "$APP/setup.sh" ] && [ -f "$APP/kit/kit.json" ] && [ -f "$KFHOME/game/.complete" ]; then
    echo "bringing the installed game and mod packs to this version (setup.sh refresh)"
    KARTFRAME_HOME=$KFHOME bash "$APP/setup.sh" refresh ||
        echo "warning: setup.sh refresh did not finish; the next start of the game finishes it"
fi

# The Frame's own controller models, converted from this Frame's SteamVR (lane C's script, if present).
if [ "$MODELS" = 1 ] && [ -f "$HERE/frame-controller-models.py" ]; then
    python3 "$HERE/frame-controller-models.py" "$KFHOME/UserData/controller_models/frame" ||
        echo "warning: could not convert SteamVR's Frame controller models"
fi

APPID=none
LAUNCH="\"$APP/kartframe.sh\" %command%"
if [ -n "$KARTFRAME_SKIP_STEAM" ]; then
    echo "KARTFRAME_SKIP_STEAM set: no Steam shortcut"
elif [ -n "$KARTFRAME_STEAM_DIR" ]; then
    # Offline: every userdata/*/config/shortcuts.vdf of the (copied) Steam folder.
    for CFG in "$STEAM"/userdata/*/config; do
        [ -d "$CFG" ] || continue
        APPID=$(python3 "$HERE/steam-cef.py" --vdf "$CFG/shortcuts.vdf" --name "$NAME" --exe "\"$EXE\"" \
            --startdir "\"$KFHOME/bin\"" --opts "$LAUNCH" ${OLD_NAME:+--old-name "$OLD_NAME"})
        echo "shortcut '$NAME' written to $CFG/shortcuts.vdf (appid $APPID)"
        GRID=$CFG/grid
    done
    [ "$APPID" != none ] || echo "warning: no userdata/*/config in $STEAM; no shortcut written"
else
    CEF="python3 $HERE/steam-cef.py"
    # The shortcut by its name, else by the name up to 1.1.0, renamed in place (same appid, art and play time).
    EXISTING=$($CEF "(() => { const apps = (appStore.allApps || []).filter(a => a.app_type === 1073741824); for (const a of apps) { if (a.display_name === '$NAME') return a.appid; } if ('$OLD_NAME') { for (const a of apps) { if (a.display_name === '$OLD_NAME') { SteamClient.Apps.SetShortcutName(a.appid, '$NAME'); return 'r' + a.appid; } } } return 0; })()" 2> /dev/null || echo 0)
    if [ "$EXISTING" != "0" ] && [ -n "$EXISTING" ]; then
        EXISTING=${EXISTING//\"/}   # steam-cef.py prints JSON: the "r<appid>" string comes quoted
        case $EXISTING in r*) EXISTING=${EXISTING#r}; echo "renamed the '$OLD_NAME' shortcut to '$NAME' (appid $EXISTING)" ;; esac
        APPID=$EXISTING
        echo "Steam already has a '$NAME' shortcut (appid $APPID): updating it"
        $CEF "(() => { SteamClient.Apps.SetShortcutExe($APPID, '\"$EXE\"'); SteamClient.Apps.SetShortcutStartDir($APPID, '\"$KFHOME/bin\"'); return 1; })()" > /dev/null
    else
        APPID=$($CEF "(async () => { const id = await SteamClient.Apps.AddShortcut('$NAME', '$EXE', '$KFHOME/bin', ''); SteamClient.Apps.SetShortcutName(id, '$NAME'); return id; })()")
        echo "added the '$NAME' shortcut (appid $APPID)"
    fi
    $CEF "(() => { SteamClient.Apps.SetShortcutLaunchOptions($APPID, '$LAUNCH'); return 1; })()" > /dev/null
    GRID=$(ls -d "$STEAM"/userdata/*/config 2> /dev/null | head -1)/grid
fi

# Library art; Steam finds it by the shortcut's appid. frame/art/art.py unless --art DIR is given: Mario Kart Wii
# key art from SteamGridDB for the portrait, wide and hero, with our logo put over the game's title by the kit's
# kartframe-mods (art-title), our logo and icon; a slot whose download fails gets the backdrop in frame/art/set.
# Anything replaced is backed up under ~/.local/share/icon-backups.
if [ "$NOART" = 0 ] && [ "$APPID" != none ] && [ -n "$GRID" ]; then
    if [ -n "$ART" ]; then
        mkdir -p "$GRID"
        for kind in p:p wide: hero:_hero logo:_logo icon:_icon; do
            f=$ART/${kind%%:*}.png
            [ -f "$f" ] && cp "$f" "$GRID/$APPID${kind#*:}.png" && echo "art: $GRID/$APPID${kind#*:}.png"
        done
    elif [ -f "$HERE/art/art.py" ]; then
        [ -n "$KARTFRAME_STEAM_DIR" ] && export KARTFRAME_ART_SGDB=${KARTFRAME_ART_SGDB:-no}   # a copied Steam folder: no network
        HELPER=
        for h in "$APP/kit/bin/kartframe-mods" "$KFHOME/bin/kartframe-mods"; do [ -x "$h" ] && HELPER=$h && break; done
        python3 "$HERE/art/art.py" --grid "$GRID" --appid "$APPID" --home "$KFHOME" ${HELPER:+--helper "$HELPER"} ||
            echo "warning: could not install the library art"
        # The dock icon: Steam's own call when Steam is live; offline, an edit of the copied shortcuts.vdf.
        if [ -n "$KARTFRAME_STEAM_DIR" ]; then
            for CFG in "$STEAM"/userdata/*/config; do
                [ -f "$CFG/shortcuts.vdf" ] && python3 "$HERE/art/art.py" --vdf "$CFG/shortcuts.vdf" --appid "$APPID" --copy \
                    --icon "$KFHOME/art/icon.png" > /dev/null 2>&1 || true
            done
        else
            $CEF "(() => { SteamClient.Apps.SetShortcutIcon($APPID, '$KFHOME/art/icon.png'); return 1; })()" > /dev/null 2>&1 ||
                echo "note: Steam did not take the dock icon; with Steam stopped run: python3 $HERE/art/art.py --vdf <userdata>/config/shortcuts.vdf --appid $APPID"
        fi
    fi
fi

cat << MSG

Installed in $APP.
$([ "$APPID" != none ] && echo "Steam library entry \"$NAME\" (appid $APPID) runs $EXE through $APP/kartframe.sh.")
Game data: frame/setup.sh <your Mario Kart Wii disc image>  (once)
Then launch it from the library with SteamVR running.
Logs: $KFHOME/sessions/latest/ (launch.log, game.log, vrtiming.log, report.txt)
MSG
