#!/usr/bin/env bash
# KartFrame first-run setup. Everything here runs on the user's own Frame from the user's own disc;
# nothing derived from the disc is ever stored in the repository, the kit or a release.
#
#   setup.sh [--force] <iso>               everything below, in order; idempotent and resumable
#   setup.sh extract   <iso> <dest>        disc -> <dest>/{DATA,main.dol,StaticR.rel,.complete}
#   setup.sh translate <assets> <outdir>   translator pipeline -> <outdir>/{generated,build/base}
#   setup.sh build                         compile the translation against the kit, link kartframe, install
#   setup.sh status                        what is done
#   setup.sh --profile <id> [<descriptor>] build a Pulsar pack (the Mods page): $KARTFRAME_HOME/mods/<id>/{build,bin}
#                                          from its pack descriptor (default mods/<id>/profile.yml); needs the
#                                          extracted game and the kit; resumable like the base build
#
# After an app update (a new kit):
#   setup.sh refresh [--all]               the base game and every installed pack brought to the new kit, the
#                                          cheap way where it can (the relink); packs that need a full build only
#                                          with --all. What install.sh runs after an update (the updater's hook)
#   setup.sh update                        the base game only, from the extracted disc
#   setup.sh plan [--profile <id>]         what the base game (or a pack) needs: current, relink, full <why>, none
#   setup.sh record                        writes the build record of trees built before records existed, for
#                                          the kit installed now (install.sh, before it replaces the old kit)
#   setup.sh commit [--profile <id>]       a build waiting in bin.next takes over (kartframe.sh, at each start)
#
# Steps of `setup.sh <iso>` (about 20 minutes unattended, mostly the compile):
#   1. extract    nodtool verifies RMCP01 and the main.dol / StaticR.rel hashes; -> $KARTFRAME_HOME/game
#   2. translate  the translator (recompiler) -> $KARTFRAME_HOME/build/{generated,build}
#   3. build      the translated shards are compiled with the kit's flags and the bundled toolchain,
#                 linked against the kit -> $KARTFRAME_HOME/bin/kartframe (+ resources, kartframe.fingerprint)
#   4. seed       portable.txt and UserData/Config.toml (only when missing)
#
# Environment:
#   KARTFRAME_HOME        data folder, everything user-specific lives here (default ~/.local/share/KartFrame);
#                         portable.txt there keeps the game's own data out of ~/.local/share/WiiCompiled
#   KARTFRAME_KIT         the game kit (default <this dir>/kit)
#   KARTFRAME_TOOLCHAIN   portable toolchain root with bin/clang (default <this dir>/toolchain, else the
#                         cache, else toolchain.sh makes it)
#   KARTFRAME_TRANSLATOR  published Translator.Cli (default <this dir>/translator/Translator.Cli, else cache)
#   KARTFRAME_CACHE       downloads (default ~/.cache/kartframe)
#   KARTFRAME_JOBS        parallel shard compiles (default 3, fewer when RAM is short)
#   KARTFRAME_THREADS     translator threads (default nproc)
#   KARTFRAME_PROGRESS    file to keep "<percent> <stage> <text>" in while a pack builds (the Mods page reads it)
#   KARTFRAME_PROGRESS_TEXT  the text of those lines instead of each step's own ("Updating for this version")
#   KARTFRAME_PROGRESS_RANGE "<lo> <hi>": the part of the progress bar this run fills (default "0 100")
#
# After a kit update a build recompiles only what the update changed for it: see "what a kit update
# recompiles" below (kit-build/compiled.record). A new build is installed through bin.next (the base game's
# and each pack's), which waits there while that game runs (kartframe.sh swaps it in at the next start).
# One setup.sh at a time works on a build tree; another one for the same tree exits with status 3.
set -euo pipefail

NODTOOL_VERSION=v2.0.0-alpha.10   # the version upstream's NodToolProvider.cs pins
NODTOOL_SHA256=b0d94617ed2393334845669cc1f74f1e4fce0d6acb24e8be28c479689a1b907b
NODTOOL_URL=https://github.com/encounter/nod/releases/download/$NODTOOL_VERSION/nodtool-linux-aarch64

here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
repo=$(cd "$here/.." && pwd)
cache=${KARTFRAME_CACHE:-$HOME/.cache/kartframe}
home=${KARTFRAME_HOME:-$HOME/.local/share/KartFrame}

# The kit carries the project files and runtime sources the translator reads (workspace/); in a
# source tree they are the repo's own.
kit_dir() {
    local k=${KARTFRAME_KIT:-$here/kit}
    [[ -f $k/kit.json ]] && { (cd "$k" && pwd); return; }
    return 1
}
workspace_src() {
    local k
    if k=$(kit_dir) && [[ -d $k/workspace/projects ]]; then echo "$k/workspace"; else echo "$repo"; fi
}
recomp=$(workspace_src)/projects/mkwii/recomp.yml

fail() { echo "setup.sh: error: $*" >&2; exit 1; }
step() { printf '[setup] %s\n' "$*"; }
sha256_of() { sha256sum "$1" | awk '{print $1}'; }
# What the translator reads besides the disc: recomp.yml, MAP.txt and, of the runtime (its native registration
# root, recomp.yml runtime:), every .cpp/.h/.hpp under runtime/src, as Translator.Core's
# NativeSourceParsing.ReadDirectory. The rest of a kit (its objects, headers, flags) never changes a translation.
translation_inputs_sha() {
    local ws=$1
    { (cd "$ws/runtime/src" && find . -type f \( -iname '*.cpp' -o -iname '*.h' -o -iname '*.hpp' \) -print0 | LC_ALL=C sort -z | xargs -0 -r sha256sum --)
      sha256sum < "$ws/projects/mkwii/MAP.txt"; sha256sum < "$ws/projects/mkwii/recomp.yml"; } | sha256sum | awk '{print $1}'
}
now() { date +%s.%N; }
elapsed() { awk -v a="$1" -v b="$(now)" 'BEGIN{printf "%.1fs", b-a}'; }
# progress <percent> <stage> <text...>: one line, replaced atomically, when KARTFRAME_PROGRESS is set. With
# KARTFRAME_PROGRESS_RANGE="<lo> <hi>" the percent is mapped into that part of the bar (refresh shares one bar
# out between the base game and the packs; the app updater gives refresh the end of its own bar).
progress_range() { read -r PR_LO PR_HI <<< "${KARTFRAME_PROGRESS_RANGE:-0 100}"; PR_LO=${PR_LO:-0}; PR_HI=${PR_HI:-100}; }
progress() {
    [[ -n ${KARTFRAME_PROGRESS:-} ]] || return 0
    local pct=$1 stage=$2; shift 2
    progress_range; pct=$(( PR_LO + pct * (PR_HI - PR_LO) / 100 ))
    printf '%s %s %s\n' "$pct" "$stage" "$*" > "$KARTFRAME_PROGRESS.tmp" && mv -f "$KARTFRAME_PROGRESS.tmp" "$KARTFRAME_PROGRESS"
}

# sha256 pin for inputs.<dol|rel> in recomp.yml
pin() {
    awk -v key="$1:" '
        $1 == key { found = 1; next }
        found && $1 == "sha256:" { print $2; exit }' "$recomp"
}

ensure_nodtool() {
    local dir=$cache/nodtool/$NODTOOL_VERSION bin
    bin=$dir/nodtool
    if [[ -x $bin && $(sha256_of "$bin") == "$NODTOOL_SHA256" ]]; then echo "$bin"; return; fi
    mkdir -p "$dir"
    step "fetching nodtool $NODTOOL_VERSION" >&2
    curl -fsSL -o "$bin.tmp" "$NODTOOL_URL"
    [[ $(sha256_of "$bin.tmp") == "$NODTOOL_SHA256" ]] || { rm -f "$bin.tmp"; fail "nodtool sha256 mismatch"; }
    chmod +x "$bin.tmp"; mv -f "$bin.tmp" "$bin"
    echo "$bin"
}

cmd_extract() {
    [[ $# -eq 2 ]] || fail "usage: setup.sh extract <iso> <dest>"
    local iso=$1 dest=$2 nod t0 id staging dol_pin rel_pin
    [[ -r $iso ]] || fail "cannot read $iso"
    dol_pin=$(pin dol); rel_pin=$(pin rel)
    [[ -n $dol_pin && -n $rel_pin ]] || fail "could not read the sha256 pins from $recomp"
    nod=$(ensure_nodtool)

    # Header first: a wrong disc fails in a second, before anything is written.
    id=$("$nod" info "$iso" 2>/dev/null | sed -n 's/^Game ID: \(\S*\).*/\1/p' | head -n1 || true)
    [[ $id == RMCP01 ]] || fail "this disc is '${id:-unreadable}', not RMCP01 (Mario Kart Wii, PAL)"

    mkdir -p "$dest"
    dest=$(cd "$dest" && pwd)
    staging=$dest/DATA.extracting
    rm -rf "$staging" "$dest/.complete"
    t0=$(now)
    step "extracting the data partition (takes a minute or two)"
    "$nod" extract -q "$iso" "$staging"

    local dol=$staging/sys/main.dol rel=$staging/files/rel/StaticR.rel
    [[ -f $dol && -f $rel ]] || { rm -rf "$staging"; fail "nodtool did not produce sys/main.dol and files/rel/StaticR.rel"; }
    [[ $(sha256_of "$dol") == "$dol_pin" ]] || { rm -rf "$staging"; fail "main.dol sha256 differs from the pin; wrong disc revision"; }
    [[ $(sha256_of "$rel") == "$rel_pin" ]] || { rm -rf "$staging"; fail "StaticR.rel sha256 differs from the pin; wrong disc revision"; }

    # Same layout as upstream's Linux setup (DiscTool.cs): DATA/ is kept, dvd_root points at it, and
    # the two translator inputs are copied next to it.
    rm -rf "$dest/DATA"
    mv "$staging" "$dest/DATA"
    cp -f "$dest/DATA/sys/main.dol" "$dest/main.dol"
    cp -f "$dest/DATA/files/rel/StaticR.rel" "$dest/StaticR.rel"
    cat > "$dest/.complete" <<EOT
game_id=RMCP01
nodtool=$NODTOOL_VERSION
main.dol.sha256=$dol_pin
StaticR.rel.sha256=$rel_pin
layout:
  main.dol, StaticR.rel   translator inputs (copies of DATA/sys/main.dol, DATA/files/rel/StaticR.rel)
  DATA/                   nodtool data partition: sys/, files/ (the runtime's [paths] dvd_root)
EOT
    step "extract done in $(elapsed "$t0"): $dest"
}

translator_bin() {
    local t=${KARTFRAME_TRANSLATOR:-}
    if [[ -z $t ]]; then
        for t in "$here/translator/Translator.Cli" "$cache/translator/Translator.Cli"; do [[ -x $t ]] && break; done
    fi
    [[ -x $t ]] || fail "translator not found at $t (run frame/publish-translator.sh, or set KARTFRAME_TRANSLATOR)"
    echo "$t"
}

# The translator resolves recomp.yml's workspace-relative paths (workspace_root ../.., Assets/*,
# projects/mkwii/MAP.txt, runtime/src), so <outdir> is laid out like upstream's workspace root:
# projects/, Assets/ and runtime/ are links, generated/ and build/base/ are the outputs.
cmd_translate() {
    [[ $# -eq 2 ]] || fail "usage: setup.sh translate <assets> <outdir>"
    local assets out tr threads t0 t1 entry
    assets=$(cd "$1" && pwd); mkdir -p "$2"; out=$(cd "$2" && pwd)
    [[ -f $assets/main.dol && -f $assets/StaticR.rel ]] || fail "$assets lacks main.dol / StaticR.rel (run extract first)"
    tr=$(translator_bin)
    threads=${KARTFRAME_THREADS:-$(nproc)}
    rm -rf "$out/generated" "$out/build"
    rm -f "$out/projects" "$out/Assets" "$out/runtime"
    local ws; ws=$(workspace_src)
    ln -s "$ws/projects" "$out/projects"
    ln -s "$assets" "$out/Assets"
    ln -s "$ws/runtime" "$out/runtime"
    local gen=$out/generated functions=$out/generated/functions meta=$out/generated/base_translation_output.json
    local basedir=$out/build/base project=$out/projects/mkwii/recomp.yml
    mkdir -p "$gen" "$basedir"
    entry=$(awk '/^translation:/{t=1} t && /^[[:space:]]*-[[:space:]]*0[xX][0-9a-fA-F]+[[:space:]]*$/{gsub(/[[:space:]-]/,""); print; exit}' "$recomp")
    [[ -n $entry ]] || fail "no translation entry point in $recomp"

    # The sequence of Launcher/local-build.sh, base product only, with the Linux assembly flavour.
    t0=$(now); t1=$t0
    step "translate-recursive $entry"
    "$tr" translate-recursive "$entry" --project "$project" --outdir "$functions" \
        --output-metadata "$meta" --production-source-bundle "$gen/base_translation_sources.bin" \
        --no-function-files --prune-stale --threads "$threads"
    step "translate-recursive: $(elapsed "$t1")"; t1=$(now)
    "$tr" emit-base-manifest --project "$project" --out "$basedir" \
        --functions-dir "$functions" --translation-output-metadata "$meta" --region P
    step "emit-base-manifest: $(elapsed "$t1")"; t1=$(now)
    "$tr" generate-data-init --project "$project" --target-os linux
    step "generate-data-init: $(elapsed "$t1")"; t1=$(now)
    "$tr" emit-build-shards --project "$project" --base-metadata "$meta" \
        --base-functions-dir "$functions" --native-source-dir "$out/runtime/src" --out "$gen/build_shards"
    step "emit-build-shards: $(elapsed "$t1")"
    step "translate done in $(elapsed "$t0"): $out"
}

# ---- the kit --------------------------------------------------------------------------------------

# The fingerprint of a kit: sha256 over (sha256 of kit.json without its "fingerprint" line, sha256 of
# the kit.sha256 file manifest). frame/export-kit.py computes the same value; verify_kit also
# checks every file against the manifest.
kit_fingerprint_of() {
    local k=$1 body man
    body=$(grep -v '^  "fingerprint"' "$k/kit.json" | sha256sum | awk '{print $1}')
    man=$(sha256_of "$k/kit.sha256")
    printf '%s\n%s\n' "$body" "$man" | sha256sum | awk '{print $1}'
}
verify_kit() {
    local k=$1 want got
    want=$(sed -n 's/^  "fingerprint": "\([0-9a-f]*\)".*/\1/p' "$k/kit.json")
    [[ -n $want ]] || fail "$k/kit.json has no fingerprint"
    got=$(kit_fingerprint_of "$k")
    [[ $got == "$want" ]] || fail "the kit's kit.json or kit.sha256 was changed (fingerprint $got, expected $want)"
    # symlinks are listed as "<hash>  <path> -> <target>" and are not checked by sha256sum
    (cd "$k" && grep -v ' -> ' kit.sha256 | sha256sum -c --quiet) || fail "the kit has damaged or missing files; reinstall it"
    echo "$want"
}

# toolchain_find: the toolchain that is there (nothing is made); toolchain_root makes one when there is none.
toolchain_find() {
    local c
    for c in "${KARTFRAME_TOOLCHAIN:-}" "$here/toolchain" "$here/toolchain/toolchain-aarch64" \
             "$cache/toolchain/toolchain-aarch64"; do
        [[ -n $c && -x $c/bin/clang++ && -x $c/bin/ld.lld && -x $c/bin/ninja && -x $c/bin/cmake ]] && { (cd "$c" && pwd); return; }
    done
    return 1
}
toolchain_root() {
    toolchain_find && return
    [[ -x $here/toolchain.sh ]] || fail "no toolchain (set KARTFRAME_TOOLCHAIN, or run toolchain.sh)"
    step "making the toolchain (toolchain.sh; downloads about 1.8 GB)" >&2
    "$here/toolchain.sh"
}

# Parallel compiles: each translated shard needs about 2.5 GB at peak, so RAM caps the default 3.
default_jobs() {
    local avail_kb n
    avail_kb=$(awk '/^MemAvailable:/{print $2}' /proc/meminfo)
    n=$(( avail_kb / 2621440 ))
    (( n > 3 )) && n=3
    (( n < 1 )) && n=1
    echo "$n"
}

# ---- what a kit update recompiles ------------------------------------------------------------------
# The kit's files reach the Frame from a tarball (or FrameDrop's zip) with one fixed mtime, at the same path
# every time, so ninja cannot see that a header changed: after an update it would link the old objects against
# the new kit whatever changed. So each successful build leaves a record (kit-build/compiled.record) of the
# content and mtime of every file its objects read (ninja's own dependency lists), and the next build compares
# contents, not times:
#   t  what the translated code read (the translated and pack shards, their precompiled headers): the
#      translated ABI. Any change, or another compiler, rebuilds everything (the full ~30 minute build).
#   r  what the small objects read (data, registration, dispatch, blob): a change rebuilds only those.
#   w  the translation's own files.
# A file whose content is unchanged gets its recorded mtime back, so a translation run that rewrote a file
# identically, or an installer that unpacked the kit with new times, recompiles nothing; changed translation
# files recompile through ninja as usual. Unchanged t keeps the compiled translated code: only the small
# objects and the link run (the relink). A tree without a record is rebuilt in full once; install.sh writes
# the record of a tree built before records existed (setup.sh record) before it replaces the old kit.
RECORD_VERSION="kartframe-compiled-record 2"

compiler_id() {  # the compiler that really runs (the kit's "compiler" is the one it was exported with)
    local tc=$1
    { "$tc/bin/clang++" --version; sha256_of "$(readlink -f "$tc/bin/clang++")"; } | sha256sum | awk '{print $1}'
}

# record_write <bld> <kit> <ws> <fp> <compiler id>: after a successful build (TC_NINJA set).
record_write() {
    local bld=$1 kit=$2 ws=$3 fp=$4 cid=$5 tmp=$1/compiled.record.tmp rkit rws
    rkit=$(readlink -f "$kit"); rws=$(readlink -f "$ws")
    # class<TAB>path for every dependency ninja recorded
    "$TC_NINJA" -C "$bld" -t deps 2>/dev/null | awk '
        /^[^ \t]/ { o = $1; sub(/:$/, "", o); c = (o ~ /\/obj\/(translated|modextra)\// || o ~ /\/pch\/(translated|modextra)\.pch$/) ? "t" : "r"; next }
        /^    [^ ]/ { sub(/^    /, ""); print c "\t" $0 }' | sort -u > "$tmp.deps" || return 1
    [[ -s $tmp.deps ]] || return 1
    cut -f2 "$tmp.deps" | sort -u > "$tmp.paths"
    # realpath, sha256, mtime of each, in the order of $tmp.paths
    paste <(xargs -d '\n' -a "$tmp.paths" realpath -m --) <(xargs -d '\n' -a "$tmp.paths" sha256sum -- | awk '{print $1}') \
          <(xargs -d '\n' -a "$tmp.paths" stat -c '%.9Y' --) "$tmp.paths" > "$tmp.files" || return 1
    [[ $(wc -l < "$tmp.files") == $(wc -l < "$tmp.paths") ]] || return 1
    {
        echo "$RECORD_VERSION"
        printf 'kit\t%s\ncompiler\t%s\n' "$fp" "$cid"
        (cd "$kit/include" && find . -type f -printf 'include\t%P\n' | sort)
        awk -F'\t' -v rkit="$rkit/" -v rws="$rws/" '
            NR == FNR { cls[$2] = cls[$2] $1; next }
            { real = $1; sha = $2; mt = $3; p = $4
              ws = index(real, rws) == 1 && index(real, rkit) != 1
              if (ws) { printf "w\t%s\t%s\t%s\n", sha, mt, p; next }
              if (cls[p] ~ /t/) printf "t\t%s\t%s\t%s\n", sha, mt, p
              if (cls[p] ~ /r/) printf "r\t%s\t%s\t%s\n", sha, mt, p }' "$tmp.deps" "$tmp.files"
    } > "$tmp" || return 1
    mv -f "$tmp" "$bld/compiled.record"
    rm -f "$tmp.deps" "$tmp.paths" "$tmp.files"
}

# translated_abi <record> <bld>: the translated ABI fingerprint (compiler, the translated rules' commands,
# the content of what the translated code read), for the log and kartframe.build.txt.
translated_abi() {
    { awk -F'\t' '$1 == "compiler" { print } $1 == "t" { print $1 "\t" $2 "\t" $4 }' "$1"
      grep -A1 -E '^rule (cc_translated|cc_modextra|pch_translated|pch_modextra)$' "$2/build.ninja" 2>/dev/null || true; } | sha256sum | awk '{print $1}'
}

# record_check <bld> <kit> <fp> <compiler id>: prints "fresh", "relink", "relink small <what>" or "full <why>".
# relink: the translated code is kept; "relink small" also drops the small objects (their inputs changed).
record_check() {
    local bld=$1 kit=$2 fp=$3 cid=$4 rec=$1/compiled.record line
    [[ -d $bld/obj ]] || { echo fresh; return; }
    [[ -f $rec && $(head -n1 "$rec") == "$RECORD_VERSION" ]] || { echo "full no record of what the compiled code was built from"; return; }
    if [[ -f $bld/building-for && $(cat "$bld/building-for") != "$fp" ]]; then
        echo "full an unfinished build for another kit"; return
    fi
    [[ $(awk -F'\t' '$1 == "compiler" { print $2 }' "$rec") == "$cid" ]] || { echo "full another compiler"; return; }
    # A header added to the kit can shadow one the translated code read under the same name (or answer
    # a __has_include in the kit's own headers it read).
    local added
    added=$(comm -13 <(awk -F'\t' '$1 == "include" { print $2 }' "$rec" | sort) <(cd "$kit/include" && find . -type f -printf '%P\n' | sort)) || true
    if [[ -n $added ]]; then
        line=$(awk -F'\t' '
            NR == FNR { n = $0; sub(/.*\//, "", n); add[n] = $0; next }
            $1 == "t" { n = $4; sub(/.*\//, "", n); if (n in add) { print add[n]; exit } }' <(echo "$added") "$rec") || true
        [[ -n $line ]] && { echo "full the kit has a new $line, named like a header the translated code read"; return; }
        line=$(awk -F'\t' -v k="$(readlink -f "$kit")/include/" '$1 == "t" && index($4, k) == 1 { print $4 }' "$rec" |
               xargs -r -d '\n' grep -l '__has_include' -- 2>/dev/null | head -n1) || true
        [[ -n $line ]] && { echo "full the kit has new headers and $(basename "$line") asks for headers by name"; return; }
    fi
    line=$(awk -F'\t' '$1 == "t" { print $2 "  " $4 }' "$rec" | sha256sum -c --quiet 2>&1 | sed -n '1{s/^sha256sum: //; s/: FAILED.*//p; s/: No such file.*//p}') || true
    [[ -z $line ]] || { echo "full the translated code read $line, which is different now"; return; }
    line=$(awk -F'\t' '$1 == "r" { print $2 "  " $4 }' "$rec" | sha256sum -c --quiet 2>&1 | sed -n '1{s/^sha256sum: //; s/: FAILED.*//p; s/: No such file.*//p}') || true
    if [[ -n $line ]]; then echo "relink small $line"; else echo relink; fi
}

# record_restore_times <bld>: every recorded file whose content is unchanged gets its recorded mtime back
# (the kit's own files too: an install that gave them new times must not look like a change to ninja).
record_restore_times() {
    local rec=$1/compiled.record n=0 sha mt p
    while IFS=$'\t' read -r sha mt p; do
        touch -m -d "@$mt" -- "$p" 2>/dev/null && n=$((n + 1))
    done < <(awk -F'\t' '$1 == "w" || $1 == "t" || $1 == "r" { print $2 "\t" $3 "\t" $4 }' "$rec" | sort -u -t$'\t' -k3,3 |
             while IFS=$'\t' read -r sha mt p; do
                 [[ -f $p ]] || continue
                 [[ $(stat -c '%.9Y' -- "$p") == "$mt" ]] && continue
                 [[ $(sha256sum -- "$p" | awk '{print $1}') == "$sha" ]] && printf '%s\t%s\t%s\n' "$sha" "$mt" "$p"
             done)
    echo "$n"
}

# ---- installing a build ---------------------------------------------------------------------------
# A build goes into <bin>.next first and becomes <bin> once complete (kartframe.build.txt is written last).
# While that game runs it waits there, and kartframe.sh swaps it in at the next start: a running game finds
# its resources beside its executable (/proc/self/exe), so its folder is never changed under it.

# Is <dir>/kartframe the executable of a running process?
bin_in_use() {
    local exe=$1/kartframe p e
    for p in /proc/[0-9]*/exe; do
        e=$(readlink "$p" 2>/dev/null) || continue
        [[ $e == "$exe" || $e == "$exe (deleted)" ]] && return 0
    done
    return 1
}
# commit_bin <dest>: <dest>.next becomes <dest> unless <dest>'s game runs. Files in <dest> that the build does
# not make (a development install's kartframe-mods) are carried over.
commit_bin() {
    local dest=$1 e
    [[ -f $dest.next/kartframe.build.txt ]] || return 1
    if bin_in_use "$dest"; then step "the game runs this build now: the new one waits in $dest.next for the next start"; return 0; fi
    if [[ -d $dest ]]; then
        for e in "$dest"/* "$dest"/.[!.]*; do
            [[ -e $e && ! -e $dest.next/${e##*/} && ${e##*/} != kartframe.new ]] && cp -a "$e" "$dest.next/"
        done
    fi
    rm -rf "$dest.old"
    { [[ ! -e $dest ]] || mv -T "$dest" "$dest.old"; } && mv -T "$dest.next" "$dest" && rm -rf "$dest.old"
}
# built_for <dest> <fp>: <dest> (or its waiting <dest>.next) holds a build for this kit.
built_for() {
    local d
    for d in "$1" "$1.next"; do
        [[ -x $d/kartframe && -f $d/kartframe.build.txt && $(head -n1 "$d/kartframe.fingerprint" 2>/dev/null) == "$2" ]] && return 0
    done
    return 1
}

# One setup.sh at a time per build tree (the base game's, each pack's): kartframe.sh, the Mods page's jobs and
# install.sh may all start one. Held until this process (or the subshell that took it) exits; kartframe.sh
# takes the same lock for its bin.next swap. A tree that is busy is not waited for: exit 3.
lock_tree() {
    mkdir -p "$1"
    command -v flock > /dev/null || return 0
    exec {LOCK_FD}> "$1/setup.lock"
    flock -n "$LOCK_FD" || { echo "setup.sh: another setup.sh is working on $1" >&2; exit 3; }
}

cmd_build() {
    local id="" slug="" dest=$home/bin
    if [[ ${1:-} == --profile ]]; then id=${2:?usage: setup.sh build [--profile <id>]}; shift 2; fi
    [[ $# -eq 0 ]] || fail "usage: setup.sh build [--profile <id>]"
    local kit tc fp jobs out bld t0 t1 tr cid mode label
    kit=$(kit_dir) || fail "no kit at ${KARTFRAME_KIT:-$here/kit} (set KARTFRAME_KIT)"
    out=$home/build
    if [[ -n $id ]]; then out=$home/mods/$id/build; dest=$home/mods/$id/bin; slug=${id//-/_}; fi
    [[ -f $out/generated/build_shards/shards.cmake ]] || fail "no translation in $out (run setup.sh translate first)"
    tc=$(toolchain_root)
    TC_NINJA=$tc/bin/ninja
    t0=$(now)
    step "checking the kit"
    fp=$(verify_kit "$kit")
    jobs=${KARTFRAME_JOBS:-$(default_jobs)}
    bld=$out/kit-build
    label=${KARTFRAME_PROGRESS_TEXT:-Building}
    step "build: kit ${fp:0:12}, toolchain $("$tc/bin/clang++" --version | sed -n 's/.*version \(\S*\).*/\1/p'), $jobs parallel compiles"
    cid=$(compiler_id "$tc")
    mode=$(record_check "$bld" "$kit" "$fp" "$cid")
    case $mode in
        fresh) step "compiled code: none yet, a full build" ;;
        full*) step "compiled code: a full build (${mode#full })"; rm -rf "$bld" ;;
        relink*) step "compiled code: the translated code is kept (its translated ABI $(translated_abi "$bld/compiled.record" "$bld" | cut -c1-12) is unchanged)" ;;
    esac
    mkdir -p "$bld"
    "$tc/bin/cmake" -DKIT="$kit" -DWORKSPACE="$out" -DBUILD="$bld" -DTOOLCHAIN="$tc" -DJOBS="$jobs" \
        ${slug:+-DPROFILE="$slug"} \
        -P "$kit/kitbuild.cmake" > "$bld/kitbuild.log" 2>&1 || { cat "$bld/kitbuild.log" >&2; fail "kitbuild.cmake failed"; }
    if [[ $mode == relink* ]]; then
        step "unchanged files given back their recorded times: $(record_restore_times "$bld")"
        if [[ $mode == "relink small "* ]]; then
            step "the small objects are rebuilt (${mode#relink small } changed)"
            rm -rf "$bld/obj/runtime" "$bld/obj/product" "$bld/obj/asm" "$bld/pch/product.pch" "$bld/pch/runtime.pch"
        fi
        # the kit's objects and libraries keep their fixed mtime too: the link always runs for another kit
        [[ $(awk -F'\t' '$1 == "kit" { print $2 }' "$bld/compiled.record") == "$fp" ]] || rm -f "$bld/kartframe"
    fi
    printf '%s\n' "$fp" > "$bld/building-for"
    t1=$(now)
    # The compile is most of a pack build: 40-99 % of the Mods page's progress row.
    run_ninja() {
        progress_range
        nice -n 5 "$tc/bin/ninja" -C "$bld" -j"$jobs" 2>&1 | tee "$bld/ninja.log" | awk -v pf="${KARTFRAME_PROGRESS:-}" -v label="$label" -v lo="$PR_LO" -v hi="$PR_HI" '
            /^\[[0-9]+\/[0-9]+\]/ {
                n++; split(substr($1, 2), f, "/"); sub(/\]$/, "", f[2])
                if (pf != "" && f[2] > 0) { printf "%d compile %s · %s of %s\n", lo + int((40 + int(59 * f[1] / f[2])) * (hi - lo) / 100), label, f[1], f[2] > (pf ".tmp"); close(pf ".tmp"); system("mv -f \"" pf ".tmp\" \"" pf "\"") }
                if (n % 10 == 0 || /LINK|PCH/) print "[setup] " $1 " " $2 " " $3; fflush() ; next }
            { print }'
    }
    if ! run_ninja; then
        # A kept tree that does not build (clang refusing the kept precompiled header, say): from scratch once.
        [[ $mode == relink* ]] || fail "compile or link failed; the log is $bld/ninja.log (rerun setup.sh to resume)"
        step "the build with the kept translated code failed; a full build instead"
        mode="full the relink failed"
        rm -rf "$bld"; mkdir -p "$bld"
        "$tc/bin/cmake" -DKIT="$kit" -DWORKSPACE="$out" -DBUILD="$bld" -DTOOLCHAIN="$tc" -DJOBS="$jobs" \
            ${slug:+-DPROFILE="$slug"} \
            -P "$kit/kitbuild.cmake" > "$bld/kitbuild.log" 2>&1 || { cat "$bld/kitbuild.log" >&2; fail "kitbuild.cmake failed"; }
        printf '%s\n' "$fp" > "$bld/building-for"
        run_ninja || fail "compile or link failed; the log is $bld/ninja.log (rerun setup.sh to resume)"
    fi
    [[ -x $bld/kartframe ]] || fail "no kartframe was produced; see $bld/ninja.log"
    step "compile and link: $(elapsed "$t1")"
    local abi=""
    if record_write "$bld" "$kit" "$out" "$fp" "$cid"; then
        rm -f "$bld/building-for"
        abi=$(translated_abi "$bld/compiled.record" "$bld")
        step "translated ABI ${abi:0:12} ($(grep -c '^t' "$bld/compiled.record") files), recorded"
    else
        rm -f "$bld/compiled.record"
        step "warning: could not record what the build read; the next kit update rebuilds it in full"
    fi

    # Install: the binary, what the game wants beside it, and the record of which kit it was built for,
    # through <bin>.next (commit_bin): never changed under its running game.
    local inst=$dest.next
    rm -rf "$inst"
    mkdir -p "$inst"
    cp -f "$bld/kartframe" "$inst/kartframe.new" && mv -f "$inst/kartframe.new" "$inst/kartframe"
    local r
    for r in "$kit"/resources/*; do
        rm -rf "${inst:?}/$(basename "$r")"; cp -a "$r" "$inst/"
    done
    printf '%s\n' "$fp" > "$inst/kartframe.fingerprint"
    tr=$(translator_bin)
    {
        echo "kit_fingerprint=$fp"
        echo "translated_abi=$abi"
        echo "build_mode=${mode%% *}"
        echo "translator_sha256=$(sha256_of "$tr")"
        echo "toolchain=$("$tc/bin/clang++" --version | head -n1)"
        echo "game_id=$(sed -n 's/^game_id=//p' "$home/game/.complete" 2>/dev/null)"
        echo "jobs=$jobs"
        echo "built=$(date -u +%Y-%m-%dT%H:%M:%SZ)"
        echo "binary_sha256=$(sha256_of "$inst/kartframe")"
        if [[ -n $id ]]; then
            echo "profile=$id"
            echo "code_pul_sha256=$(cat "$out/code_pul.sha256" 2>/dev/null)"
            echo "descriptor_sha256=$(cat "$out/descriptor.sha256" 2>/dev/null)"
        fi
    } > "$inst/kartframe.build.txt.tmp" && mv -f "$inst/kartframe.build.txt.tmp" "$inst/kartframe.build.txt"
    commit_bin "$dest" || fail "could not install the new build in $dest"
    step "build done in $(elapsed "$t0"): $dest/kartframe"
}

# ---- Pulsar packs ---------------------------------------------------------------------------------
# A pack's build tree is a workspace of its own (mods/<id>/build), laid out like the base one: the base
# translation in it knows the pack's patched addresses (translate-recursive --profile-file), which a
# base tree made without the pack never does, so the base install's translation cannot stand in for it.
# Within a pack, a new Code.pul that patches the same translated functions (an update, another
# edition of the same pack) keeps that base translation (check-base-mod-awareness) and only the
# pack's own code is translated again.

# yaml_value <file> <key>: a top-level scalar of the pack descriptor
yaml_value() { sed -n "s/^$2:[[:space:]]*\"\{0,1\}\([^\"]*\)\"\{0,1\}[[:space:]]*$/\1/p" "$1" | head -n1; }

cmd_translate_pack() {
    [[ $# -eq 2 ]] || fail "usage: setup.sh translate-pack <id> <descriptor>"
    local id=$1 desc mdir out tr threads t0 t1 entry slug
    desc=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
    [[ $(yaml_value "$desc" id) == "$id" ]] || fail "$desc does not describe pack '$id'"
    slug=${id//-/_}
    mdir=$home/mods/$id; out=$mdir/build
    [[ -f $home/game/main.dol && -f $home/game/StaticR.rel ]] || fail "extract the game first (setup.sh <iso>)"
    tr=$(translator_bin)
    threads=${KARTFRAME_THREADS:-$(nproc)}
    mkdir -p "$out"
    rm -f "$out/projects" "$out/Assets" "$out/runtime"
    local ws; ws=$(workspace_src)
    ln -s "$ws/projects" "$out/projects"
    ln -s "$home/game" "$out/Assets"
    ln -s "$ws/runtime" "$out/runtime"
    local gen=$out/generated functions=$out/generated/functions meta=$out/generated/base_translation_output.json
    local basedir=$out/build/base project=$out/projects/mkwii/recomp.yml modout=$out/build/mods/${slug}_full_cpp
    local code_pul key
    code_pul=$(dirname "$desc")/$(yaml_value "$desc" code_pul)
    [[ -f $code_pul ]] || fail "the pack has no Code.pul at $code_pul"
    entry=$(awk '/^translation:/{t=1} t && /^[[:space:]]*-[[:space:]]*0[xX][0-9a-fA-F]+[[:space:]]*$/{gsub(/[[:space:]-]/,""); print; exit}' "$recomp")
    # The base translation reads the runtime's sources too (their native registrations, the guest state
    # each native function touches): an app update that changes them translates it again. That costs the
    # translation's minutes only; identical output keeps the compiled code (the build's record).
    key=$(printf '%s\n%s\n%s\n' "$(sha256_of "$tr")" "$(sha256_of "$home/game/.complete")" \
          "$(translation_inputs_sha "$ws")" | sha256sum | awk '{print $1}')

    t0=$(now); t1=$t0
    if [[ -f $out/translate-base.key && $(cat "$out/translate-base.key") == "$key" && -f $meta && -d $basedir ]] &&
       "$tr" check-base-mod-awareness --project "$project" --profile-file "$desc" --translation-output-metadata "$meta" >/dev/null; then
        step "base translation: kept (the pack patches the same translated functions)"
    else
        progress 2 translate "${KARTFRAME_PROGRESS_TEXT:-Translating the game for the pack}"
        rm -rf "$gen" "$out/build" "$out/translate-base.key"
        mkdir -p "$gen" "$basedir"
        step "translate-recursive $entry (aware of $id)"
        "$tr" translate-recursive "$entry" --project "$project" --profile-file "$desc" --outdir "$functions" \
            --output-metadata "$meta" --production-source-bundle "$gen/base_translation_sources.bin" \
            --no-function-files --prune-stale --threads "$threads"
        step "translate-recursive: $(elapsed "$t1")"; t1=$(now)
        "$tr" emit-base-manifest --project "$project" --out "$basedir" \
            --functions-dir "$functions" --translation-output-metadata "$meta" --region P
        printf '%s\n' "$key" > "$out/translate-base.key"
    fi
    # (a quote inside "${...:-...}" opens a quoted string in bash, so this default is a variable)
    local code_text="Translating the pack's code"
    progress 25 translate "${KARTFRAME_PROGRESS_TEXT:-$code_text}"
    "$tr" translate-mod --project "$project" --profile-file "$desc" \
        --base-manifest "$basedir/$(awk '$1 == "base_manifest_stem:" {print $2; exit}' "$recomp")_manifest.json" \
        --base-translation-output-metadata "$meta" --out "$modout" --emit-cpp --target-os linux --threads "$threads"
    step "translate-mod: $(elapsed "$t1")"; t1=$(now)
    progress 35 translate "${KARTFRAME_PROGRESS_TEXT:-Preparing the build}"
    "$tr" generate-data-init --project "$project" --target-os linux
    "$tr" emit-build-shards --project "$project" --profile-file "$desc" --base-metadata "$meta" \
        --base-functions-dir "$functions" --native-source-dir "$out/runtime/src" --out "$gen/build_shards" \
        --resolved-profile "$modout/resolved_dispatch_profile.json" --mod-cpp-dir "$modout/cpp"
    sha256_of "$code_pul" > "$out/code_pul.sha256"
    sha256_of "$desc" > "$out/descriptor.sha256"
    step "pack translate done in $(elapsed "$t0"): $out"
}

# The translation depends on the translator, the game and what the translator reads of the kit
# (translation_inputs_sha), and for a pack on its descriptor and Code.pul; never on the rest of the kit, so an
# app update that leaves those alone keeps it.
base_translate_key() {
    printf '%s\n%s\n%s\n' "$(sha256_of "$(translator_bin)")" "$(sha256_of "$home/game/.complete")" \
        "$(translation_inputs_sha "$(workspace_src)")" | sha256sum | awk '{print $1}'
}
pack_translate_key() {  # <descriptor>
    printf '%s\n%s\n%s\n%s\n' "$(sha256_of "$(translator_bin)")" "$(sha256_of "$1")" "$(sha256_of "$home/game/.complete")" \
        "$(translation_inputs_sha "$(workspace_src)")" | sha256sum | awk '{print $1}'
}
pack_translated() {  # <pack build dir> <descriptor>: its translation is current
    [[ -f $1/translate.done && $(cat "$1/translate.done") == "$(pack_translate_key "$2")" &&
       $(cat "$1/code_pul.sha256" 2>/dev/null) == "$(sha256_of "$(dirname "$2")/$(yaml_value "$2" code_pul)" 2>/dev/null)" ]]
}

cmd_pack() {
    [[ $# -ge 1 && $# -le 2 ]] || fail "usage: setup.sh --profile <id> [<descriptor>]"
    local id=$1 desc=${2:-$home/mods/$1/profile.yml} t0 kit fp
    [[ $id =~ ^[a-z0-9]+(-[a-z0-9]+)*$ ]] || fail "'$id' is not a pack id"
    [[ -f $desc ]] || fail "no pack descriptor at $desc"
    kit=$(kit_dir) || fail "no kit at ${KARTFRAME_KIT:-$here/kit} (set KARTFRAME_KIT)"
    local out=$home/mods/$id/build bin=$home/mods/$id/bin
    lock_tree "$out"
    fp=$(verify_kit "$kit")
    t0=$(now)
    step "pack $id (kit ${fp:0:12})"
    local want; want=$(pack_translate_key "$desc")
    if pack_translated "$out" "$desc"; then
        step "translate: already done for this pack and translator"
    else
        rm -f "$out/translate.done"
        cmd_translate_pack "$id" "$desc"
        printf '%s\n' "$want" > "$out/translate.done"
    fi
    if [[ -x $bin.next/kartframe && $(cat "$bin.next/kartframe.fingerprint" 2>/dev/null) == "$fp" && $bin.next/kartframe -nt $out/translate.done ]]; then
        commit_bin "$bin" || true
        step "build: already done (waiting in $bin.next while its game runs)"
    elif [[ -x $bin/kartframe && $(cat "$bin/kartframe.fingerprint" 2>/dev/null) == "$fp" && $bin/kartframe -nt $out/translate.done ]]; then
        step "build: already done"
    else
        progress 40 compile "${KARTFRAME_PROGRESS_TEXT:-Building}"
        cmd_build --profile "$id"
    fi
    progress 100 done "Ready"
    step "pack $id finished in $(elapsed "$t0"): $bin/kartframe"
}

# portable.txt keeps the game's own data (Config.toml, NAND, Cache, Logs) under $home/UserData; the
# Config.toml seed is written only when there is none.
cmd_seed() {
    mkdir -p "$home/UserData" "$home/bin"
    : > "$home/portable.txt"
    [[ -f $home/UserData/Config.toml ]] && return 0
    local seed
    for seed in "$here/Config.frame.toml" "$here/../frame/Config.frame.toml"; do [[ -f $seed ]] && break; done
    if [[ -f $seed ]]; then
        sed "s|@DVD_ROOT@|$home/game/DATA|" "$seed" > "$home/UserData/Config.toml"
    else
        printf '[paths]\ndvd_root = "%s"\n' "$home/game/DATA" > "$home/UserData/Config.toml"
    fi
    step "seeded $home/UserData/Config.toml"
}

cmd_status() {
    local k
    echo "KARTFRAME_HOME  $home"
    [[ -f $home/game/.complete ]] && echo "extract         done ($(sed -n 's/^game_id=//p' "$home/game/.complete"))" || echo "extract         not done"
    [[ -f $home/build/translate.done ]] && echo "translate       done" || echo "translate       not done"
    [[ -x $home/bin/kartframe ]] && echo "build           done (kit $(cut -c1-12 "$home/bin/kartframe.fingerprint" 2>/dev/null))" || echo "build           not done"
    if k=$(kit_dir); then echo "kit             $k ($(sed -n 's/^  "fingerprint": "\(.\{12\}\).*/\1/p' "$k/kit.json"))"; else echo "kit             none"; fi
    [[ -f $home/bin.next/kartframe.build.txt ]] && echo "waiting         a new build in $home/bin.next (the next start uses it)"
    return 0
}

# ---- the base game ------------------------------------------------------------------------------------

# cmd_base <force> <fp>: the base game's translation and build up to date with the installed kit (the base tree
# locked by the caller). Translates again only when what the translator reads changed.
cmd_base() {
    local force=$1 fp=$2 key d
    key=$(base_translate_key)
    if [[ $force == 0 && -f $home/build/translate.done && $(cat "$home/build/translate.done") == "$key" ]]; then
        step "translate: already done for this translator and these runtime sources"
    else
        rm -f "$home/build/translate.done"
        progress 2 translate "${KARTFRAME_PROGRESS_TEXT:-Translating the game}"
        cmd_translate "$home/game" "$home/build"
        printf '%s\n' "$key" > "$home/build/translate.done"
    fi
    for d in "$home/bin" "$home/bin.next"; do
        if [[ $force == 0 && -x $d/kartframe && $(head -n1 "$d/kartframe.fingerprint" 2>/dev/null) == "$fp" \
              && $(sed -n 's/^binary_sha256=//p' "$d/kartframe.build.txt" 2>/dev/null) == "$(sha256_of "$d/kartframe")" \
              && $d/kartframe -nt $home/build/translate.done ]]; then
            [[ $d == "$home/bin.next" ]] && { commit_bin "$home/bin" || true; }
            step "build: already done for this kit"
            return 0
        fi
    done
    cmd_build
}

# ---- after an app update ------------------------------------------------------------------------------
# An update brings a new kit (a new fingerprint). The base game and every pack were built for the old one.
# What they need (setup.sh plan): usually only the relink, since the translated code reads few kit headers
# (frame/DEV.md, "App updates and the build record"); a full build when one of those changed.

# cmd_update: the base game for the installed kit, from the extracted disc (no disc image needed).
cmd_update() {
    [[ $# -eq 0 ]] || fail "usage: setup.sh update"
    [[ -f $home/game/.complete ]] || fail "the game is not extracted yet; run setup.sh <iso> first"
    local kit fp t0
    t0=$(now)
    kit=$(kit_dir) || fail "no kit at ${KARTFRAME_KIT:-$here/kit} (set KARTFRAME_KIT)"
    lock_tree "$home/build"
    fp=$(verify_kit "$kit")
    step "base game for kit ${fp:0:12}"
    cmd_base 0 "$fp"
    step "update finished in $(elapsed "$t0")"
}

# cmd_plan [--profile <id>]: what the base game (or a pack) needs for the installed kit, one line:
#   current       built for it (perhaps waiting in bin.next)
#   relink        the translated code is kept: the link and the few files that changed
#   relink translate   the same, after the translation runs again (the runtime's sources changed; the
#                 translator writes the same code, so the compiled code is still kept)
#   full <why>    everything is compiled again
#   none          not built
cmd_plan() {
    local id="" out=$home/build dest=$home/bin kit fp tc m
    if [[ ${1:-} == --profile ]]; then
        id=${2:-}; [[ $id =~ ^[a-z0-9]+(-[a-z0-9]+)*$ ]] || fail "usage: setup.sh plan [--profile <id>]"
        out=$home/mods/$id/build; dest=$home/mods/$id/bin
    fi
    kit=$(kit_dir) || fail "no kit at ${KARTFRAME_KIT:-$here/kit} (set KARTFRAME_KIT)"
    fp=$(verify_kit "$kit")
    [[ -x $dest/kartframe || -x $dest.next/kartframe ]] || { echo none; return 0; }
    built_for "$dest" "$fp" && { echo current; return 0; }
    tc=$(toolchain_find) || { echo "full no toolchain yet"; return 0; }
    m=$(record_check "$out/kit-build" "$kit" "$fp" "$(compiler_id "$tc")")
    case $m in
        fresh) echo "full no compiled code" ;;
        relink*)
            if [[ -n $id ]]; then pack_translated "$out" "$home/mods/$id/profile.yml" && echo relink || echo "relink translate"
            else [[ $(cat "$out/translate.done" 2>/dev/null) == "$(base_translate_key)" ]] && echo relink || echo "relink translate"; fi ;;
        *) echo "$m" ;;
    esac
}

# cmd_record: the record (see "what a kit update recompiles") of every build tree that was built before
# records existed, against the kit and toolchain installed now. install.sh runs it with the OLD kit and toolchain
# before it replaces them; otherwise the first update after 1.1.0 would rebuild everything once. Only a
# complete tree built for this kit, that ninja has nothing left to do for, is recorded.
cmd_record() {
    local kit fp tc cid out dest bld n=0
    kit=$(kit_dir) || { step "record: no kit, nothing to record"; return 0; }
    fp=$(verify_kit "$kit")
    tc=$(toolchain_find) || { step "record: no toolchain, nothing to record"; return 0; }
    # The compiler the trees were built with, never another one found instead (install.sh names the old one).
    if [[ -n ${KARTFRAME_TOOLCHAIN:-} && $tc != "$(cd "$KARTFRAME_TOOLCHAIN" 2>/dev/null && pwd)" ]]; then
        step "record: no toolchain at $KARTFRAME_TOOLCHAIN, nothing to record"; return 0
    fi
    TC_NINJA=$tc/bin/ninja; cid=$(compiler_id "$tc")
    for out in "$home/build" "$home"/mods/*/build; do
        bld=$out/kit-build
        [[ -d $bld/obj && -f $bld/build.ninja ]] || continue
        [[ -f $bld/compiled.record && $(head -n1 "$bld/compiled.record") == "$RECORD_VERSION" ]] && continue
        dest=$home/bin; [[ $out == "$home/build" ]] || dest=$(dirname "$out")/bin
        if ! built_for "$dest" "$fp" || [[ -f $bld/building-for ]]; then step "record: $out was not built for this kit; skipped"; continue; fi
        if ! "$TC_NINJA" -C "$bld" -n 2>/dev/null | grep -q 'no work to do'; then step "record: $out has unfinished work; skipped"; continue; fi
        # ninja's "no work" is blind to kit changes (every release pins the same mtimes), so a tree that an older
        # setup.sh brought over from an earlier kit can hold PCHs and objects compiled against that kit's headers.
        # Only a tree whose every object and PCH is newer than this kit's unpacking (kit.json's ctime, which the
        # tarball does not pin) is known to be compiled against it; any other gets one full build.
        if [[ -n $(find "$bld" -type f \( -name '*.o' -o -name '*.pch' \) ! -newermc "$kit/kit.json" -print -quit 2>/dev/null) ]]; then
            step "record: $out has objects older than this kit; skipped"; continue
        fi
        if (lock_tree "$out"; record_write "$bld" "$kit" "$out" "$fp" "$cid"); then
            n=$((n + 1)); step "record: $out recorded"
        else
            step "record: could not record $out"
        fi
    done
    step "record: $n build trees recorded"
}

# cmd_refresh [--all]: everything built brought to the installed kit, cheapest first: the base game, then each
# installed pack that needs only the relink. A pack that needs a full build is left for the Mods page (or the
# wrapper, when it is chosen) unless --all is given. Safe while the game runs: new builds wait in bin.next.
cmd_refresh() {
    local all=0 rc=0 d id p n i lo hi
    local -a work=()
    [[ ${1:-} == --all ]] && { all=1; shift; }
    [[ $# -eq 0 ]] || fail "usage: setup.sh refresh [--all]"
    if [[ -f $home/game/.complete ]] && [[ -x $home/bin/kartframe || -x $home/bin.next/kartframe ]]; then
        work+=(base)
    fi
    for d in "$home"/mods/*/; do
        id=$(basename "$d")
        [[ $id =~ ^[a-z0-9]+(-[a-z0-9]+)*$ && -f $d/profile.yml ]] || continue
        [[ -x $d/bin/kartframe || -x $d/bin.next/kartframe ]] || continue
        p=$(cmd_plan --profile "$id") || { rc=1; continue; }
        case $p in
            none|current) step "refresh: pack $id is built for this kit" ;;
            relink|"relink translate") work+=("$id") ;;
            *)
                if [[ $all == 1 ]]; then work+=("$id")
                else step "refresh: pack $id needs a full build (${p#full }); its Rebuild on the Mods page, or setup.sh --profile $id"; fi ;;
        esac
    done
    # Each tree fills its own equal part of the caller's progress range (the app updater's bar).
    progress_range; lo=$PR_LO; hi=$PR_HI; n=${#work[@]}
    for ((i = 0; i < n; i++)); do
        id=${work[i]}
        export KARTFRAME_PROGRESS_RANGE="$((lo + (hi - lo) * i / n)) $((lo + (hi - lo) * (i + 1) / n))"
        if [[ $id == base ]]; then
            ( cmd_update ) || { rc=1; step "refresh: the base game was not updated"; }
        else
            ( cmd_pack "$id" ) || { rc=1; step "refresh: pack $id was not updated"; }
        fi
    done
    export KARTFRAME_PROGRESS_RANGE="$lo $hi"
    progress 100 done "Ready"
    return $rc
}

# ---- everything -------------------------------------------------------------------------------------

cmd_all() {
    local force=0
    [[ ${1:-} == --force ]] && { force=1; shift; }
    [[ $# -eq 1 ]] || fail "usage: setup.sh [--force] <iso>"
    local iso=$1 t0 kit fp
    t0=$(now)
    kit=$(kit_dir) || fail "no kit at ${KARTFRAME_KIT:-$here/kit} (set KARTFRAME_KIT)"
    mkdir -p "$home"
    [[ -w $home ]] || fail "cannot write to $home"
    step "KARTFRAME_HOME=$home"
    lock_tree "$home/build"
    fp=$(verify_kit "$kit")

    if [[ $force == 0 && -f $home/game/.complete ]]; then
        step "extract: already done ($home/game); use --force to redo"
    else
        cmd_extract "$iso" "$home/game"
    fi
    cmd_base "$force" "$fp"
    cmd_seed
    step "setup finished in $(elapsed "$t0"). Launch the game from Steam (or $home/bin/kartframe through the wrapper)."
}

case "${1:-}" in
    extract)   shift; cmd_extract "$@" ;;
    translate) shift; cmd_translate "$@" ;;
    build)     shift; if [[ ${1:-} == --profile ]]; then lock_tree "$home/mods/${2:?}/build"; else lock_tree "$home/build"; fi; cmd_build "$@" ;;
    translate-pack) shift; lock_tree "$home/mods/${1:?}/build"; cmd_translate_pack "$@" ;;
    --profile) shift; cmd_pack "$@" ;;
    update)    shift; cmd_update "$@" ;;
    refresh)   shift; cmd_refresh "$@" ;;
    plan)      shift; cmd_plan "$@" ;;
    commit)    shift  # kartframe.sh: a build waiting in bin.next takes over (the tree locked; not while that game runs)
               if [[ ${1:-} == --profile ]]; then [[ ${2:-} =~ ^[a-z0-9]+(-[a-z0-9]+)*$ ]] || fail "usage: setup.sh commit [--profile <id>]"
                   lock_tree "$home/mods/$2/build"; commit_bin "$home/mods/$2/bin" || true
               else lock_tree "$home/build"; commit_bin "$home/bin" || true; fi ;;
    record)    shift; cmd_record "$@" ;;
    status)    cmd_status ;;
    seed)      cmd_seed ;;
    ""|-h|--help) sed -n '2,/^set -euo/p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 2 ;;
    *)         cmd_all "$@" ;;
esac
