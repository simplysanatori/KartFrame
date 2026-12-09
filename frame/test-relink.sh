#!/bin/bash
# What an app update rebuilds (setup.sh, kit-build/compiled.record), with the host's clang and small kits made
# here in the release's shape: every kit file has the tarball's one fixed mtime and the kit is always at the same
# path, so ninja alone never sees a header change. The translator is a stand-in that writes a small translation.
#
#   frame/test-relink.sh [work dir]
#   KF_MODS_TOOL=<build>/kartframe-mods frame/test-relink.sh    also part 2 (below)
#
# Part 1, setup.sh on its own. A pack (deluxe-x) is built in full, then the kit is updated as a release would:
#   - a VR-only header and the kit's own object change: the translated code is kept, only the link runs, and the
#     binary is the same as a clean build against that kit;
#   - the translation is written again with the same content: still kept; one shard changes: only it compiles;
#   - the kit unpacked with new mtimes, same content: still kept;
#   - a new VR header: still kept;
#   - a header the translated code reads (ppc_runtime.h) changes: everything is rebuilt, and the game shows the
#     new value (ninja alone would have kept the old objects: checked too);
#   - a new header named like one the translated code read, an unfinished build for another kit, no record:
#     full builds; setup.sh record writes the missing record of a tree built for the installed kit;
#   - plan says none / current / relink / full; a second setup.sh on a busy tree exits 3;
#   - the new build waits in bin.next while the pack's game runs, and commit swaps it in after.
# Part 2, the whole update on the desktop: install.sh, kartframe.sh and the real kartframe-mods. The base game and
# a pack built for kit v1 without a record (as 1.1.0 left them); install.sh of v2 records them with the old kit and
# relinks both; the next start runs the pack with no setup work. Then a kit whose translated-facing header changed
# lands without install.sh: the start rebuilds the base game, the pack gives way to it and its rebuild runs as a
# Mods job; the Mods status says stale, then not; the start after runs the pack. Last, a relink made while the pack
# runs waits in bin.next and the next start swaps it in.
set -u
REPO=$(cd "$(dirname "$0")/.." && pwd)
W=${1:-$(mktemp -d /tmp/kf-relink-XXXXXX)}
rm -rf "$W"; mkdir -p "$W"; W=$(cd "$W" && pwd)
fails=0
check() { local name=$1; shift; if "$@" > /dev/null 2>&1; then echo "ok   $name"; else echo "FAIL $name"; fails=$((fails + 1)); fi; }
has() { grep -qE -- "$2" "$1"; }

for t in clang clang++ ld.lld ninja cmake python3 flock; do command -v "$t" > /dev/null || { echo "skip: no $t"; exit 0; }; done
mkdir -p "$W/tc/bin"
for t in clang clang++ ld.lld ninja cmake; do ln -s "$(command -v $t)" "$W/tc/bin/$t"; done
PIN='2026-01-01 00:00Z'
put() { mkdir -p "$(dirname "$1")"; printf '%s\n' "$2" > "$1"; }

# ---- the translator's stand-in: emit-build-shards writes the translation (gen-translation.sh), the rest is quiet
cat > "$W/gen-translation.sh" << 'GEN'
#!/bin/bash
# gen-translation.sh <generated dir>: base shards, one pack (deluxe-x) and the data files. shard_6's body comes
# from shard6.txt beside this script when it exists (a translation that really changed).
GEN=$1 W=$(dirname "$0")
put() { mkdir -p "$(dirname "$1")"; printf '%s\n' "$2" > "$1"; }
b=$GEN/build_shards
mkdir -p "$b/base_common" "$b/base_registration" "$b/mod"
for i in 0 1 2 3 4 5 6 7; do
    s="int shard_$i() { return rt_scale() * $((i + 1)); }"
    [ $i = 6 ] && [ -f "$W/shard6.txt" ] && s=$(cat "$W/shard6.txt")
    [ $i = 7 ] && s="#include \"vr/mkw_vr_instrumentation.h\"
int shard_7() { return vr_observe(rt_scale() * 8); }"
    put "$b/base_common/shard_$i.cpp" "$s"
done
put "$b/base_common/shard_top.cpp" 'int shard_0(); int shard_1(); int shard_2(); int shard_3(); int shard_4(); int shard_5(); int shard_6(); int shard_7();
int translated_value() { return shard_0() + shard_1() + shard_2() + shard_3() + shard_4() + shard_5() + shard_6() + shard_7(); }'
put "$b/mod/mod_0.cpp" 'int mod_shard() { return rt_scale(); }'
put "$b/base_registration/registration_0.cpp" 'int product_value() { return 7; }'
put "$b/mod/registration_dx.cpp" 'int product_value() { return 70; }'
put "$GEN/mod_data_patches.cpp" 'int modextra_value = 3;'
put "$GEN/data_sections_init.cpp" '#include "runtime_extra.h"
int data_value = rt_extra();'
put "$GEN/guest_symbol_table.cpp" 'int guest_symbols = 2;'
put "$GEN/data_sections_init_blobs.S" '.section .rdata,"dr"
.globl kf_blob
kf_blob: .byte 1'
cat > "$b/shards.cmake" << EOF
# Translator-owned stable shard graph; do not edit.
set(MKW_TRANSLATED_SHARD_ROOT "$b")
set(MKW_BASE_COMMON_SHARDS
$(for i in 0 1 2 3 4 5 6 7 top; do echo "  \"$b/base_common/shard_$i.cpp\""; done)
)
set(MKW_BASE_PORTABLE_SENSITIVE_SHARDS)
set(MKW_BASE_REGISTRATION_SOURCES "$b/base_registration/registration_0.cpp")
set(MKW_MOD_PROFILES "deluxe_x")
set(MKW_MOD_DELUXE_X_ID "deluxe-x")
set(MKW_MOD_DELUXE_X_SHARDS "$b/mod/mod_0.cpp")
set(MKW_MOD_DELUXE_X_PORTABLE_SENSITIVE_SHARDS)
set(MKW_MOD_DELUXE_X_REGISTRATION_SOURCES "$b/mod/registration_dx.cpp")
set(MKW_MOD_DELUXE_X_EXTRA_SOURCES "$GEN/mod_data_patches.cpp")
EOF
GEN
cat > "$W/translator" << TR
#!/bin/bash
# The translator's stand-in (setup.sh calls it as the real one).
cmd=\$1; shift; out=; meta=
while [ \$# -gt 0 ]; do case \$1 in --out|--outdir) out=\$2; shift ;; --output-metadata) meta=\$2; shift ;; esac; shift; done
echo "\$cmd" >> "$W/translator.calls"
[ -n "\$meta" ] && { mkdir -p "\$(dirname "\$meta")"; echo '{}' > "\$meta"; }
case \$cmd in
    emit-build-shards) bash "$W/gen-translation.sh" "\$(dirname "\$out")" ;;
    emit-base-manifest|translate-mod) mkdir -p "\$out" ;;
esac
exit 0
TR
chmod +x "$W/gen-translation.sh" "$W/translator"

# ---- a kit --------------------------------------------------------------------------------------------
kit_files() {  # SCALE (ppc_runtime.h, read by the translated code) ONBOARD (vr/onboarding.h, read only by the kit's object)
    put "$KIT/include/mkw_pch.h" '#pragma once
#include <cstdint>
#include "ppc_runtime.h"
#include "abi_bridge.h"'
    put "$KIT/include/ppc_runtime.h" "#pragma once
inline int rt_scale() { return $1; }"
    put "$KIT/include/abi_bridge.h" '#pragma once
struct CpuContext { uint32_t r[32]; };'
    put "$KIT/include/vr/mkw_vr_instrumentation.h" '#pragma once
inline int vr_observe(int v) { return v; }'
    put "$KIT/include/runtime_extra.h" '#pragma once
inline int rt_extra() { return 1; }'
    put "$KIT/include/vr/onboarding.h" "#pragma once
inline const char* onboarding_text() { return \"$2\"; }"
    put "$KIT/src/main.cpp" '#include <cstdio>
#include <cstdlib>
#include <unistd.h>
#include "vr/onboarding.h"
int translated_value();
int product_value();
extern int modextra_value __attribute__((weak));
int main() {
    if (const char* s = std::getenv("KF_TEST_SLEEP")) sleep(std::atoi(s));
    std::printf("%s %d %d %d\n", onboarding_text(), translated_value(), product_value(), &modextra_value ? modextra_value : 0);
}'
    mkdir -p "$KIT/objects" "$KIT/resources"
    clang++ -O1 -I"$KIT/include" -c "$KIT/src/main.cpp" -o "$KIT/objects/001_main.o"
    printf 'dsp\n' > "$KIT/resources/dsp_coef.bin"
    cp "$REPO/frame/kitbuild.cmake" "$KIT/kitbuild.cmake"
    mkdir -p "$KIT/workspace/projects/mkwii" "$KIT/workspace/runtime/src/vr"
    : > "$KIT/workspace/projects/mkwii/MAP.txt"
    printf 'translation:\n  - 0x80004000\n' > "$KIT/workspace/projects/mkwii/recomp.yml"
    put "$KIT/workspace/runtime/src/vr/panel.cpp" "int panel() { return 1; }"
}
kit_seal() {  # kit.json, kit.sha256 and the fingerprint as export-kit.py makes them; one mtime for all, as the tarball
    local f='["-I{kit}/include", "-I{workspace}", "-O1", "-w"]' man body fp
    rm -f "$KIT/kit.json" "$KIT/kit.sha256"
    # every file but kit.json and kit.sha256 itself, as export-kit.py's manifest (this kit has no symlinks)
    (cd "$KIT" && find . -type f | sed 's|^\./||' | LC_ALL=C sort | xargs sha256sum) > "$W/kit.sha256.tmp"
    mv "$W/kit.sha256.tmp" "$KIT/kit.sha256"
    cat > "$KIT/kit.json" << EOF
{
  "schema": 1,
  "target": "host",
  "compiler": "clang",
  "sysroot": "{kit}/sysroot",
  "workspace": "{kit}/workspace",
  "compile": {
    "translated": {"flags": $f, "pch": true},
    "product": {"flags": $f, "pch": true},
    "runtime": {"flags": $f, "pch": true},
    "asm": {"flags": ["-I{kit}/include"], "pch": false}
  },
  "sources": {
    "runtime": ["{workspace}/generated/data_sections_init.cpp", "{workspace}/generated/guest_symbol_table.cpp", "{workspace}/generated/data_sections_init_blobs.S"],
    "product": ["@MKW_BASE_REGISTRATION_SOURCES"],
    "translated": ["@MKW_BASE_COMMON_SHARDS", "@MKW_BASE_PORTABLE_SENSITIVE_SHARDS"]
  },
  "link": {"output": "kartframe", "flags": ["-fuse-ld=lld"], "inputs": ["{kit}/objects/001_main.o", "{game:runtime}", "{game:product}", "{game:translated}"]},
  "resources": ["dsp_coef.bin"],
  "fingerprint": "PLACE"
}
EOF
    # the fingerprint: sha256 over (sha256 of kit.json without its fingerprint line, sha256 of kit.sha256)
    body=$(grep -v '^  "fingerprint"' "$KIT/kit.json" | sha256sum | awk '{print $1}')
    man=$(sha256sum < "$KIT/kit.sha256" | awk '{print $1}')
    fp=$(printf '%s\n%s\n' "$body" "$man" | sha256sum | awk '{print $1}')
    sed -i "s/PLACE/$fp/" "$KIT/kit.json"
    find "$KIT" -exec touch -h -d "$PIN" {} +
    echo "$fp"
}

# =====================================================================================================
# Part 1: setup.sh on its own
KIT=$W/kit HOMEDIR=$W/home ID=deluxe-x
MDIR=$HOMEDIR/mods/$ID BLD=$HOMEDIR/mods/$ID/build/kit-build GEN=$HOMEDIR/mods/$ID/build/generated
S() { env KARTFRAME_HOME="$HOMEDIR" KARTFRAME_KIT="$KIT" KARTFRAME_TOOLCHAIN="$W/tc" KARTFRAME_TRANSLATOR="$W/translator" \
          KARTFRAME_JOBS=4 bash "$REPO/frame/setup.sh" "$@"; }
N=0
build() {  # one setup.sh build of the pack; its output in $W/build-N.log, its ninja.log copied beside it
    N=$((N + 1))
    S build --profile "$ID" > "$W/build-$N.log" 2>&1
    local rc=$?
    cp "$BLD/ninja.log" "$W/ninja-$N.log" 2> /dev/null || : > "$W/ninja-$N.log"
    return $rc
}
compiled() { grep -cE "^\[[0-9]+/[0-9]+\] $1 " "$W/ninja-$N.log"; }  # compiles of a kind in the last build
game() { "$MDIR/bin/kartframe"; }
plan() { S plan --profile "$ID" 2> /dev/null; }

kit_files 2 v1; FP1=$(kit_seal); bash "$W/gen-translation.sh" "$GEN"
check "plan: none before a build" test "$(plan)" = none
check "fresh pack build" build
check "fresh: says so" has "$W/build-$N.log" "compiled code: none yet, a full build"
check "fresh: every translated shard and the pack source compiled" test "$(compiled translated)" = 10 -a "$(compiled modextra)" = 1
check "fresh: the record is written" test -s "$BLD/compiled.record"
check "fresh: translated ABI in build.txt" has "$MDIR/bin/kartframe.build.txt" "^translated_abi=[0-9a-f]{64}$"
check "fresh: the game runs" test "$(game)" = "v1 72 70 3"
check "fresh: kartframe.fingerprint is one line, the kit's" test "$(cat "$MDIR/bin/kartframe.fingerprint")" = "$FP1"
check "fresh: nothing left in bin.next" test ! -e "$MDIR/bin.next"
check "plan: current for the kit it was built for" test "$(plan)" = current
ABI1=$(sed -n 's/^translated_abi=//p' "$MDIR/bin/kartframe.build.txt")

# a second setup.sh on the same tree while one works on it: refused at once with status 3
exec 7> "$HOMEDIR/mods/$ID/build/setup.lock"; flock -n 7
S build --profile "$ID" > "$W/busy.log" 2>&1; BUSY=$?
exec 7>&-
check "busy tree: a second setup.sh exits 3 and says why" bash -c "[ $BUSY = 3 ] && grep -q 'another setup.sh is working on' '$W/busy.log'"

# ---- a VR-only update: onboarding.h and the kit's own object change, mtimes pinned as the tarball's
kit_files 2 v2; FP2=$(kit_seal)
check "VR-only update: a new kit" test "$FP2" != "$FP1"
# (this tree was built by setup.sh build alone, so nothing says its translation is current: plan says it would
# translate first; part 2 has the plain relink)
check "VR-only update: plan says relink, after the translation" test "$(plan)" = "relink translate"
check "VR-only update: builds" build
check "VR-only update: the translated code is kept" has "$W/build-$N.log" "compiled code: the translated code is kept"
check "VR-only update: no translated, pack or PCH compile" bash -c "! grep -qE '\] (translated|modextra) |PCH translated|PCH modextra' '$W/ninja-$N.log'"
check "VR-only update: the link ran" has "$W/ninja-$N.log" "LINK"
check "VR-only update: the game has the new kit's code" test "$(game)" = "v2 72 70 3"
check "VR-only update: same translated ABI" test "$(sed -n 's/^translated_abi=//p' "$MDIR/bin/kartframe.build.txt")" = "$ABI1"
check "VR-only update: build_mode relink" has "$MDIR/bin/kartframe.build.txt" "^build_mode=relink$"
RELINKED=$(sha256sum < "$MDIR/bin/kartframe")
cp -a "$BLD" "$W/kept-tree"
rm -rf "$BLD"
check "a clean build against the same kit" build
check "the relinked binary is the clean build's" test "$(sha256sum < "$MDIR/bin/kartframe")" = "$RELINKED"
rm -rf "$BLD"; mv "$W/kept-tree" "$BLD"

# ---- the translation written again, same content (a pack update's translate-mod and emit-build-shards)
sleep 1.1; bash "$W/gen-translation.sh" "$GEN"
check "same translation rewritten: builds" build
check "same translation rewritten: kept" bash -c "! grep -qE '\] (translated|modextra) ' '$W/ninja-$N.log'"
check "same translation rewritten: times given back" has "$W/build-$N.log" "given back their recorded times: [1-9]"

# one shard's translation really changes: only that one recompiles
sleep 1.1; echo 'int shard_6() { return rt_scale() * 7 + 1; }' > "$W/shard6.txt"; bash "$W/gen-translation.sh" "$GEN"
check "one shard changed: builds" build
check "one shard changed: only it recompiles" test "$(compiled translated)" = 1
check "one shard changed: the game has it" test "$(game)" = "v2 73 70 3"

# ---- the kit unpacked again with new mtimes (an installer that does not keep them), same content but onboarding.h
kit_files 2 v2b; kit_seal > /dev/null; sleep 1.1; find "$KIT" -exec touch -h {} +
check "kit with new mtimes: builds" build
check "kit with new mtimes: the translated code is kept, no PCH" bash -c "grep -q 'translated code is kept' '$W/build-$N.log' && ! grep -qE '\] (translated|modextra) |PCH translated' '$W/ninja-$N.log'"
check "kit with new mtimes: the game has the new kit's code" test "$(game)" = "v2b 73 70 3"

# ---- a new VR header
put "$KIT/include/vr/new_panel.h" '#pragma once'; kit_seal > /dev/null
check "new VR header: builds" build
check "new VR header: the translated code is kept" bash -c "grep -q 'translated code is kept' '$W/build-$N.log' && ! grep -qE '\] (translated|modextra) ' '$W/ninja-$N.log'"

# ---- a header only the runtime's objects read (runtime_extra.h): those are rebuilt, the translated code kept
put "$KIT/include/runtime_extra.h" '#pragma once
inline int rt_extra() { return 2; }'; kit_seal > /dev/null
check "runtime-only header: builds" build
check "runtime-only header: the small objects are rebuilt, saying why" has "$W/build-$N.log" "the small objects are rebuilt \(.*runtime_extra.h"
check "runtime-only header: the runtime's objects compiled, no translated one" \
    bash -c "grep -qE '\] runtime ' '$W/ninja-$N.log' && ! grep -qE '\] (translated|modextra) ' '$W/ninja-$N.log'"

# ---- a kept tree that does not link (a damaged translated object, its mtime kept): one full build instead
O=$(find "$BLD/obj/translated" -name '*_shard_3.cpp.o' | head -1); T=$(stat -c %y "$O")
echo garbage > "$O"; touch -d "$T" "$O"
kit_files 2 v2c; kit_seal > /dev/null
check "failed relink: builds" build
check "failed relink: falls back to a full build, saying so" has "$W/build-$N.log" "the build with the kept translated code failed; a full build instead"
check "failed relink: the game runs" test "$(game)" = "v2c 73 70 3"

# ---- a header the translated code reads changes (same size, same pinned mtime)
kit_files 3 v2b; kit_seal > /dev/null
# ninja alone sees nothing (the kit's mtimes are the tarball's): it keeps the old translated objects
ninja -C "$BLD" > "$W/ninja-only.log" 2>&1
check "the old way (ninja alone) keeps stale translated objects" \
    bash -c "! grep -qE '\] translated ' '$W/ninja-only.log' && [ \"\$('$BLD/kartframe')\" = 'v2c 73 70 3' ]"
check "translated-facing update: plan says full, and why" bash -c "[[ \"\$(env KARTFRAME_HOME='$HOMEDIR' KARTFRAME_KIT='$KIT' KARTFRAME_TOOLCHAIN='$W/tc' bash '$REPO/frame/setup.sh' plan --profile $ID)\" == 'full the translated code read '*ppc_runtime.h* ]]"
check "translated-facing update: builds" build
check "translated-facing update: a full build, saying why" has "$W/build-$N.log" "a full build \(the translated code read .*ppc_runtime.h"
check "translated-facing update: every translated shard and the pack source compiled" \
    test "$(compiled translated)" = 10 -a "$(compiled modextra)" = 1
check "translated-facing update: the game has the new header's value" test "$(game)" = "v2b 109 70 3"
check "translated-facing update: another translated ABI" test "$(sed -n 's/^translated_abi=//p' "$MDIR/bin/kartframe.build.txt")" != "$ABI1"

# ---- a new header named like one the translated code read (it could shadow it)
put "$KIT/include/vr/abi_bridge.h" '#pragma once'; kit_seal > /dev/null
check "shadowing header: a full build" build
check "shadowing header: says why" has "$W/build-$N.log" "a full build \(the kit has a new vr/abi_bridge.h"
rm -f "$KIT/include/vr/abi_bridge.h"; kit_seal > /dev/null; build

# ---- an unfinished build for another kit, and a tree without a record (built before records existed)
echo 0000 > "$BLD/building-for"
check "unfinished build for another kit: a full build" build
check "unfinished build for another kit: says so" has "$W/build-$N.log" "an unfinished build for another kit"
rm -f "$BLD/compiled.record"
kit_files 3 v4; kit_seal > /dev/null
check "no record, another kit: plan says full" bash -c "[[ \"\$(env KARTFRAME_HOME='$HOMEDIR' KARTFRAME_KIT='$KIT' KARTFRAME_TOOLCHAIN='$W/tc' bash '$REPO/frame/setup.sh' plan --profile $ID)\" == 'full no record'* ]]"
check "no record, another kit: a full build" build
check "no record: says so" has "$W/build-$N.log" "no record of what the compiled code was built from"
# setup.sh record: a tree built for the installed kit without a record gets one, and the next update relinks
rm -f "$BLD/compiled.record"
# not when a PCH predates this kit's unpacking (an older setup.sh kept it across an update; ninja saw nothing)
P=$(find "$BLD/pch" -name 'translated.pch' | head -1); T=$(stat -c %y "$P")
touch -d "@$(( $(stat -c %Z "$KIT/kit.json") - 1 ))" "$P"   # just before this kit was unpacked
S record > "$W/record0.log" 2>&1
check "record: not with a PCH older than this kit" bash -c "grep -q 'objects older than this kit; skipped' '$W/record0.log' && test ! -e '$BLD/compiled.record'"
touch -d "$T" "$P"
S record > "$W/record.log" 2>&1
check "record: a complete tree for this kit is recorded" bash -c "grep -q 'record: .*/mods/deluxe-x/build recorded' '$W/record.log' && test -s '$BLD/compiled.record'"
kit_files 3 v5; kit_seal > /dev/null
check "record, then a VR-only update: builds" build
check "record, then a VR-only update: the translated code is kept" bash -c "grep -q 'translated code is kept' '$W/build-$N.log' && ! grep -qE '\] (translated|modextra) ' '$W/ninja-$N.log'"
check "record, then a VR-only update: the game has it" test "$(game)" = "v5 109 70 3"
rm -f "$BLD/compiled.record"
env KARTFRAME_HOME="$HOMEDIR" KARTFRAME_KIT="$KIT" KARTFRAME_TOOLCHAIN="$W/no-such-toolchain" bash "$REPO/frame/setup.sh" record > "$W/record2.log" 2>&1
check "record: never with another toolchain than the one named" bash -c "grep -q 'record: no toolchain' '$W/record2.log' && test ! -e '$BLD/compiled.record'"
kit_files 3 v6; kit_seal > /dev/null
S record > "$W/record3.log" 2>&1
check "record: not for a tree built for another kit" bash -c "grep -q 'was not built for this kit' '$W/record3.log' && test ! -e '$BLD/compiled.record'"
build

# ---- the new build waits while the pack's game runs
KF_TEST_SLEEP=20 "$MDIR/bin/kartframe" > /dev/null &
GPID=$!
sleep 0.5
OLD=$(sha256sum < "$MDIR/bin/kartframe")
kit_files 3 v7; kit_seal > /dev/null
check "while the game runs: builds" build
check "while the game runs: the new build waits in bin.next" bash -c "[ -x '$MDIR/bin.next/kartframe' ] && [ \"\$(sha256sum < '$MDIR/bin/kartframe')\" = '$OLD' ]"
check "while the game runs: logged" has "$W/build-$N.log" "the new one waits in .*bin.next"
check "while the game runs: plan already says current" test "$(plan)" = current
kill "$GPID" 2> /dev/null; wait "$GPID" 2> /dev/null
S commit --profile "$ID" > /dev/null 2>&1
check "after the game: commit swaps it in, bin.next is gone" bash -c "[ ! -e '$MDIR/bin.next' ] && [ \"\$('$MDIR/bin/kartframe')\" = 'v7 109 70 3' ]"

# =====================================================================================================
# Part 2: the whole update on the desktop (install.sh, kartframe.sh, the real kartframe-mods)
TOOL=${KF_MODS_TOOL:-}
if [ -z "$TOOL" ] || [ ! -x "$TOOL" ]; then
    echo "part 2 skipped: set KF_MODS_TOOL to a built kartframe-mods"
else
    APP=$W/app KFH=$W/kfhome XDG=$W/xdg
    mkdir -p "$KFH" "$XDG/cache" "$W/userhome"
    rm -f "$W/shard6.txt"   # the plain translation: 36 x SCALE
    release() {  # <dir> SCALE ONBOARD: an unpacked release, as release.sh lays out the parts install.sh and the wrapper read
        local R=$1
        rm -rf "$R"; mkdir -p "$R/tools" "$R/mods" "$R/translator" "$R/toolchain/bin" "$R/kit/bin"
        cp "$REPO/frame/setup.sh" "$REPO/frame/kartframe.sh" "$REPO/frame/install.sh" "$REPO/frame/Config.frame.toml" "$REPO/frame/steam-cef.py" "$R/"
        cp "$REPO/frame/tools/vrtiming.py" "$REPO/frame/tools/session-report.py" "$REPO/frame/tools/crash-report.py" "$R/tools/"
        cp "$REPO/frame/mods/catalog.json" "$R/mods/"
        echo test > "$R/VERSION"
        cp "$W/translator" "$R/translator/Translator.Cli"
        for t in clang clang++ ld.lld ninja cmake; do ln -s "$(command -v $t)" "$R/toolchain/bin/$t"; done
        KIT=$R/kit; cp "$TOOL" "$KIT/bin/kartframe-mods"; kit_files "$2" "$3"; kit_seal
    }
    install_release() {  # <dir>: install.sh of that release, as a user runs it (no Steam, no art, no models)
        env HOME="$W/userhome" XDG_CACHE_HOME="$XDG/cache" KARTFRAME_HOME="$KFH" KARTFRAME_APP="$APP" KARTFRAME_SKIP_STEAM=1 \
            bash "$1/install.sh" --no-art --no-models "$1"
    }
    L=0
    launch() {  # one start from Steam's shortcut; the session's launch.log, setup.log and stdout.log copied as launch-L.*
        L=$((L + 1))
        env HOME="$W/userhome" XDG_CACHE_HOME="$XDG/cache" KARTFRAME_HOME="$KFH" KARTFRAME_THERMLOG=0 KARTFRAME_VRTIMING=0 \
            KARTFRAME_CORES=keep KARTFRAME_CRASH_PY=/nonexistent KARTFRAME_REPORT_PY=/nonexistent KARTFRAME_MODS_OFFLINE=1 \
            bash "$APP/kartframe.sh" "$KFH/bin/kartframe" > /dev/null 2>&1
        echo $? > "$W/launch-$L.rc"
        local s f; s=$(readlink -f "$KFH/sessions/latest")
        for f in launch setup stdout; do cp "$s/$f.log" "$W/launch-$L.$f" 2> /dev/null || : > "$W/launch-$L.$f"; done
    }
    mods() { env HOME="$W/userhome" KARTFRAME_HOME="$KFH" KARTFRAME_MODS_OFFLINE=1 "$APP/kit/bin/kartframe-mods" "$@"; }
    stale_of() { mods status | python3 -I -c 'import json,sys; print([p for p in json.load(sys.stdin)["packs"] if p["id"] == "deluxe-x"][0]["stale"])'; }
    wait_job() { local i; for ((i = 0; i < 1200; i++)); do [ -e "$KFH/mods/deluxe-x/job.json" ] || return 0; sleep 0.1; done; return 1; }
    APPS() { env KARTFRAME_HOME="$KFH" KARTFRAME_JOBS=4 bash "$APP/setup.sh" "$@"; }

    # 1.1.0's state: kit v1, the base game and deluxe-x built with no record, the pack chosen
    release "$W/rel1" 2 r1 > /dev/null
    install_release "$W/rel1" > "$W/install-1.log" 2>&1
    mkdir -p "$KFH/game"; : > "$KFH/game/main.dol"; : > "$KFH/game/StaticR.rel"; echo game_id=RMCP01 > "$KFH/game/.complete"
    mkdir -p "$KFH/mods/deluxe-x/sd"; echo pul > "$KFH/mods/deluxe-x/sd/Code.pul"
    printf 'id: deluxe-x\ncode_pul: sd/Code.pul\n' > "$KFH/mods/deluxe-x/profile.yml"
    echo '{"id": "deluxe-x", "name": "Mario Kart Wii Deluxe", "edition": "purple", "version": "10.0"}' > "$KFH/mods/deluxe-x/state.json"
    # the base game through the first-run path (setup.sh <disc>; the game is already extracted, so the disc is not read)
    APPS "$W/no-disc.iso" > "$W/v1-base.log" 2>&1 && APPS --profile deluxe-x > "$W/v1-pack.log" 2>&1
    rm -f "$KFH/build/kit-build/compiled.record" "$KFH/mods/deluxe-x/build/kit-build/compiled.record"
    echo deluxe-x > "$KFH/mods/selected"
    check "e2e v1: setup.sh's first run finishes" has "$W/v1-base.log" "setup finished in"
    check "e2e v1: base game and pack built" bash -c "[ \"\$('$KFH/bin/kartframe')\" = 'r1 72 7 0' ] && [ \"\$('$KFH/mods/deluxe-x/bin/kartframe')\" = 'r1 72 70 3' ]"
    launch
    check "e2e v1: the start runs the chosen pack" has "$W/launch-$L.stdout" "^r1 72 70 3$"

    # the update: install.sh of v2 (VR-only change): it records the old trees, installs, and relinks both
    release "$W/rel2" 2 r2 > /dev/null
    : > "$W/translator.calls"
    install_release "$W/rel2" > "$W/install-2.log" 2>&1
    check "e2e update: install.sh recorded both trees built before records, with the old kit" has "$W/install-2.log" "record: 2 build trees recorded"
    check "e2e update: install.sh ran setup.sh refresh" has "$W/install-2.log" "setup.sh refresh"
    check "e2e update: the base game and the pack kept their translated code (relinks only)" \
        bash -c "[ \$(grep -c 'compiled code: the translated code is kept' '$W/install-2.log') = 2 ] && ! grep -q 'a full build' '$W/install-2.log'"
    check "e2e update: nothing translated again (the runtime's sources did not change)" bash -c "! grep -q translate-recursive '$W/translator.calls'"
    check "e2e update: the Mods status says the pack is not stale" test "$(stale_of)" = False
    launch
    check "e2e update: the next start runs the pack, built for v2" has "$W/launch-$L.stdout" "^r2 72 70 3$"
    check "e2e update: and needed no setup work" bash -c "[ ! -s '$W/launch-$L.setup' ] && ! grep -q 'REFUSING' '$W/launch-$L.launch'"

    # a VR-only kit that lands without install.sh's refresh: the start relinks the chosen pack, then runs it
    KIT=$APP/kit; kit_files 2 r2w; kit_seal > /dev/null
    launch
    check "e2e wrapper relink: plan says relink, the pack is relinked before the start and runs" \
        bash -c "grep -q 'setup.sh plan: relink\$' '$W/launch-$L.launch' && grep -q 'relinked deluxe-x' '$W/launch-$L.launch' && grep -qx 'r2w 72 70 3' '$W/launch-$L.stdout'"
    check "e2e wrapper relink: only the link and the few changed files" \
        bash -c "grep -q 'compiled code: the translated code is kept' '$W/launch-$L.setup' && ! grep -q translate-recursive '$W/launch-$L.setup'"

    # a runtime source the translator reads changes too: the translation runs again, comes out the same, still a relink
    KIT=$APP/kit; kit_files 2 r2b; put "$KIT/workspace/runtime/src/vr/panel.cpp" "int panel() { return 2; }"; kit_seal > /dev/null
    : > "$W/translator.calls"
    APPS refresh > "$W/refresh-2b.log" 2>&1
    check "e2e runtime sources changed: translated again, the same translation, still relinks" \
        bash -c "grep -q translate-recursive '$W/translator.calls' && [ \$(grep -c 'compiled code: the translated code is kept' '$W/refresh-2b.log') = 2 ] && ! grep -qE '\] translated ' '$KFH/build/kit-build/ninja.log' '$KFH/mods/deluxe-x/build/kit-build/ninja.log'"

    # the same without install.sh's refresh: the start does not wait for the pack's translation. The base game is
    # updated (translated, relinked) and starts; the pack's translation and relink run as a Mods job.
    kit_files 2 r2c; put "$KIT/workspace/runtime/src/vr/panel.cpp" "int panel() { return 3; }"; kit_seal > /dev/null
    launch
    check "e2e wrapper, runtime sources changed: plan says relink translate, the base game starts" \
        bash -c "grep -q 'setup.sh plan: relink translate' '$W/launch-$L.launch' && grep -q 'base game updated for this kit' '$W/launch-$L.launch' && grep -qx 'r2c 72 7 0' '$W/launch-$L.stdout'"
    check "e2e wrapper, runtime sources changed: the pack's update runs as a Mods job" \
        bash -c "grep -q 'rebuild of deluxe-x for this kit started' '$W/launch-$L.launch'"
    check "e2e wrapper, runtime sources changed: the job finishes" wait_job
    check "e2e wrapper, runtime sources changed: the job translated, then kept the compiled code" \
        bash -c "grep -q 'translate-recursive' '$KFH/mods/deluxe-x/build.log' && grep -q 'compiled code: the translated code is kept' '$KFH/mods/deluxe-x/build.log'"
    launch
    check "e2e wrapper, runtime sources changed: the start after runs the pack" has "$W/launch-$L.stdout" "^r2c 72 70 3$"

    # a kit whose translated-facing header changed lands without install.sh's refresh (a cut-short update)
    kit_files 3 r3; kit_seal > /dev/null
    check "e2e full: the Mods status says the pack is stale" test "$(stale_of)" = True
    launch
    check "e2e full: the start rebuilt the base game (a full build) and started it" \
        bash -c "grep -q 'base game updated for this kit' '$W/launch-$L.launch' && grep -q 'a full build' '$W/launch-$L.setup' && grep -qx 'r3 108 7 0' '$W/launch-$L.stdout'"
    check "e2e full: the pack gave way to the base game, its rebuild started as a Mods job" \
        bash -c "grep -q 'setup.sh plan: full' '$W/launch-$L.launch' && grep -q 'rebuild of deluxe-x for this kit started' '$W/launch-$L.launch'"
    check "e2e full: the rebuild job finishes" wait_job
    check "e2e full: the job ran with the game's build policy and ended Ready" \
        bash -c "grep -q 'the game is running' '$KFH/mods/deluxe-x/build.log' && grep -q '^100 done Ready' '$KFH/mods/deluxe-x/progress'"
    check "e2e full: then the Mods status says not stale" test "$(stale_of)" = False
    launch
    check "e2e full: the start after runs the pack, built for this kit" has "$W/launch-$L.stdout" "^r3 108 70 3$"

    # a relink made while the pack runs waits in bin.next; the next start swaps it in
    KF_TEST_SLEEP=20 "$KFH/mods/deluxe-x/bin/kartframe" > /dev/null &
    GPID=$!
    sleep 0.5
    kit_files 3 r4; kit_seal > /dev/null
    APPS refresh > "$W/refresh-4.log" 2>&1
    check "e2e running pack: refresh leaves its new build in bin.next, the base game's goes to bin" \
        bash -c "[ -f '$KFH/mods/deluxe-x/bin.next/kartframe.build.txt' ] && [ ! -e '$KFH/bin.next' ] && [ \"\$('$KFH/bin/kartframe')\" = 'r4 108 7 0' ]"
    check "e2e running pack: the Mods status does not call it stale" test "$(stale_of)" = False
    kill "$GPID" 2> /dev/null; wait "$GPID" 2> /dev/null
    launch
    check "e2e running pack: the next start swaps it in and runs it" \
        bash -c "grep -q 'a new build of deluxe-x was waiting: now in bin' '$W/launch-$L.launch' && grep -qx 'r4 108 70 3' '$W/launch-$L.stdout' && [ ! -e '$KFH/mods/deluxe-x/bin.next' ]"

    # refresh leaves a pack that needs a full build for the Mods page; refresh --all builds it too
    kit_files 4 r5; kit_seal > /dev/null
    APPS refresh > "$W/refresh-5.log" 2>&1
    check "e2e refresh: a pack that needs a full build is left for the Mods page" \
        bash -c "grep -q 'refresh: pack deluxe-x needs a full build' '$W/refresh-5.log' && [ \"\$('$KFH/bin/kartframe')\" = 'r5 144 7 0' ]"
    check "e2e refresh: and the Mods status says it is stale" test "$(stale_of)" = True
    APPS refresh --all > "$W/refresh-5all.log" 2>&1
    check "e2e refresh --all: builds it too" bash -c "[ \"\$('$KFH/mods/deluxe-x/bin/kartframe')\" = 'r5 144 70 3' ]"
    check "e2e refresh --all: then not stale" test "$(stale_of)" = False
fi

echo
[ $fails = 0 ] && { echo "all passed"; rm -rf "$W"; } || { echo "$fails failed (work dir $W)"; exit 1; }
