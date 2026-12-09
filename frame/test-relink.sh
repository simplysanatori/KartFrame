#!/bin/bash
# What a kit update recompiles (setup.sh build, kit-build/compiled.record), with the host's clang and a small
# kit made here in the release's shape: every kit file has the tarball's one fixed mtime and the kit is
# always at the same path, so ninja alone never sees a header change.
#
#   frame/test-relink.sh [work dir]
#
# A pack (deluxe-x) is built in full, then the kit is updated as a release would update it:
#   - a VR-only header and the kit's own object change: the translated code is kept, only the link runs,
#     and the binary is the same as a clean build against that kit;
#   - the translation is written again with the same content (a pack update's translate): still kept;
#   - a new VR header: still kept;
#   - a header the translated code reads (ppc_runtime.h) changes: everything is rebuilt, and the game shows
#     the new value (ninja alone would have kept the old objects: checked too);
#   - a new header named like one the translated code read, an unfinished build for another kit, no record:
#     full builds;
#   - the new build waits in bin.next while the pack's game runs, and is swapped in after.
set -u
REPO=$(cd "$(dirname "$0")/.." && pwd)
W=${1:-$(mktemp -d /tmp/kf-relink-XXXXXX)}
rm -rf "$W"; mkdir -p "$W"; W=$(cd "$W" && pwd)
fails=0
check() { local name=$1; shift; if "$@" > /dev/null 2>&1; then echo "ok   $name"; else echo "FAIL $name"; fails=$((fails + 1)); fi; }
has() { grep -qE -- "$2" "$1"; }

for t in clang clang++ ld.lld ninja cmake; do command -v "$t" > /dev/null || { echo "skip: no $t"; exit 0; }; done
mkdir -p "$W/tc/bin"
for t in clang clang++ ld.lld ninja cmake; do ln -s "$(command -v $t)" "$W/tc/bin/$t"; done
printf '#!/bin/sh\nexit 0\n' > "$W/translator"; chmod +x "$W/translator"

KIT=$W/kit HOMEDIR=$W/home ID=deluxe-x
MDIR=$HOMEDIR/mods/$ID BLD=$HOMEDIR/mods/$ID/build/kit-build GEN=$HOMEDIR/mods/$ID/build/generated
PIN='2026-01-01 00:00Z'

# ---- the kit ------------------------------------------------------------------------------------
put() { mkdir -p "$(dirname "$1")"; printf '%s\n' "$2" > "$1"; }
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
    put "$KIT/include/vr/onboarding.h" "#pragma once
inline const char* onboarding_text() { return \"$2\"; }"
    put "$KIT/src/main.cpp" '#include <cstdio>
#include <cstdlib>
#include <unistd.h>
#include "vr/onboarding.h"
int translated_value();
int product_value();
extern int modextra_value;
int main() {
    if (const char* s = std::getenv("KF_TEST_SLEEP")) sleep(std::atoi(s));
    std::printf("%s %d %d %d\n", onboarding_text(), translated_value(), product_value(), modextra_value);
}'
    mkdir -p "$KIT/objects" "$KIT/resources"
    clang++ -O1 -I"$KIT/include" -c "$KIT/src/main.cpp" -o "$KIT/objects/001_main.o"
    printf 'dsp\n' > "$KIT/resources/dsp_coef.bin"
    cp "$REPO/frame/kitbuild.cmake" "$KIT/kitbuild.cmake"
    mkdir -p "$KIT/workspace/projects/mkwii" "$KIT/workspace/runtime/src"
    : > "$KIT/workspace/projects/mkwii/MAP.txt"
}
kit_seal() {  # kit.json, kit.sha256 and the fingerprint as export-kit.py makes them; one mtime for all, as the tarball
    local f='["-I{kit}/include", "-I{workspace}", "-O1", "-w"]' man body fp
    rm -f "$KIT/kit.json" "$KIT/kit.sha256"
    (cd "$KIT" && find . -type f | sed 's|^\./||' | LC_ALL=C sort | xargs sha256sum) > "$KIT/kit.sha256"
    cat > "$KIT/kit.json" << EOF
{
  "schema": 1,
  "target": "host",
  "compiler": "clang",
  "appCompat": 1,
  "minGameCompat": 1,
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
  "resources": ["dsp_coef.bin"]
}
EOF
    body=$(grep -v '^  "fingerprint"' "$KIT/kit.json" | sha256sum | awk '{print $1}')
    man=$(sha256sum < "$KIT/kit.sha256" | awk '{print $1}')
    fp=$(printf '%s\n%s\n' "$body" "$man" | sha256sum | awk '{print $1}')
    sed -i 's/^}$/  ,"fingerprint": "PLACE"\n}/' "$KIT/kit.json"
    # the fingerprint is the last key, on a line of its own, as export-kit.py writes it
    sed -i '/^  ,"fingerprint"/d; s/^  "resources": \["dsp_coef.bin"\]$/  "resources": ["dsp_coef.bin"],\n  "fingerprint": "PLACE"/' "$KIT/kit.json"
    body=$(grep -v '^  "fingerprint"' "$KIT/kit.json" | sha256sum | awk '{print $1}')
    fp=$(printf '%s\n%s\n' "$body" "$man" | sha256sum | awk '{print $1}')
    sed -i "s/PLACE/$fp/" "$KIT/kit.json"
    find "$KIT" -exec touch -h -d "$PIN" {} +
    echo "$fp"
}

# ---- the pack's translation (what setup.sh translate-pack leaves) ----------------------------------
translation() {
    local s i
    mkdir -p "$GEN/build_shards/base_common" "$GEN/build_shards/base_registration" "$GEN/build_shards/mod"
    for i in 0 1 2 3 4 5 6 7; do
        s="int shard_$i() { return rt_scale() * $((i + 1)); }"
        [ $i = 7 ] && s="#include \"vr/mkw_vr_instrumentation.h\"
int shard_7() { return vr_observe(rt_scale() * 8); }"
        put "$GEN/build_shards/base_common/shard_$i.cpp" "$s"
    done
    put "$GEN/build_shards/base_common/shard_top.cpp" 'int shard_0(); int shard_1(); int shard_2(); int shard_3(); int shard_4(); int shard_5(); int shard_6(); int shard_7();
int translated_value() { return shard_0() + shard_1() + shard_2() + shard_3() + shard_4() + shard_5() + shard_6() + shard_7(); }'
    put "$GEN/build_shards/mod/mod_0.cpp" 'int mod_shard() { return rt_scale(); }'
    put "$GEN/build_shards/base_registration/registration_0.cpp" 'int product_value() { return 7; }'
    put "$GEN/build_shards/mod/registration_dx.cpp" 'int product_value() { return 70; }'
    put "$GEN/mod_data_patches.cpp" 'int modextra_value = 3;'
    put "$GEN/data_sections_init.cpp" 'int data_value = 1;'
    put "$GEN/guest_symbol_table.cpp" 'int guest_symbols = 2;'
    put "$GEN/data_sections_init_blobs.S" '.section .rdata,"dr"
.globl kf_blob
kf_blob: .byte 1'
    local b=$GEN/build_shards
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
}

N=0
build() {  # one setup.sh build of the pack; its output in $W/build-N.log, its ninja.log copied beside it
    N=$((N + 1))
    env KARTFRAME_HOME="$HOMEDIR" KARTFRAME_KIT="$KIT" KARTFRAME_TOOLCHAIN="$W/tc" KARTFRAME_TRANSLATOR="$W/translator" \
        KARTFRAME_JOBS=4 bash "$REPO/frame/setup.sh" build --profile "$ID" > "$W/build-$N.log" 2>&1
    local rc=$?
    cp "$BLD/ninja.log" "$W/ninja-$N.log" 2> /dev/null || : > "$W/ninja-$N.log"
    return $rc
}
compiled() { grep -cE "^\[[0-9]+/[0-9]+\] $1 " "$W/ninja-$N.log"; }  # compiles of a kind in the last build
none_of() { [ "$(compiled "$1")" = 0 ]; }
game() { "$MDIR/bin/kartframe"; }

kit_files 2 v1; FP1=$(kit_seal); translation
check "fresh pack build" build
check "fresh: says so" has "$W/build-$N.log" "compiled code: none yet, a full build"
check "fresh: every translated shard and the pack source compiled" test "$(compiled translated)" = 10 -a "$(compiled modextra)" = 1
check "fresh: the record is written" test -s "$BLD/compiled.record"
check "fresh: translated ABI in build.txt" has "$MDIR/bin/kartframe.build.txt" "^translated_abi=[0-9a-f]{64}$"
check "fresh: app_compat in build.txt" has "$MDIR/bin/kartframe.build.txt" "^app_compat=1$"
check "fresh: the game runs" test "$(game)" = "v1 72 70 3"
check "fresh: kartframe.fingerprint is one line, the kit's" test "$(cat "$MDIR/bin/kartframe.fingerprint")" = "$FP1"
check "fresh: nothing left in bin.next" test ! -e "$MDIR/bin.next"
ABI1=$(sed -n 's/^translated_abi=//p' "$MDIR/bin/kartframe.build.txt")

# ---- a VR-only update: onboarding.h and the kit's own object change, mtimes pinned as the tarball's
kit_files 2 v2; FP2=$(kit_seal)
check "VR-only update: a new kit" test "$FP2" != "$FP1"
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
sleep 1.1; touch "$GEN"/build_shards/*/*.cpp "$GEN"/*.cpp "$GEN"/*.S
check "same translation rewritten: builds" build
check "same translation rewritten: kept" bash -c "! grep -qE '\] (translated|modextra) ' '$W/ninja-$N.log'"
check "same translation rewritten: times given back" has "$W/build-$N.log" "given back their times: [1-9]"

# one shard's translation really changes: only that one recompiles
sleep 1.1; put "$GEN/build_shards/base_common/shard_6.cpp" 'int shard_6() { return rt_scale() * 7 + 1; }'
check "one shard changed: builds" build
check "one shard changed: only it recompiles" test "$(compiled translated)" = 1
check "one shard changed: the game has it" test "$(game)" = "v2 73 70 3"

# ---- a new VR header
put "$KIT/include/vr/new_panel.h" '#pragma once'; FP3=$(kit_seal)
check "new VR header: builds" build
check "new VR header: the translated code is kept" bash -c "grep -q 'translated code is kept' '$W/build-$N.log' && ! grep -qE '\] (translated|modextra) ' '$W/ninja-$N.log'"

# ---- a header the translated code reads changes (same size, same pinned mtime)
cp -a "$BLD" "$W/ninja-only"
kit_files 3 v2; FP4=$(kit_seal)
check "translated-facing update: builds" build
check "translated-facing update: a full build, saying why" has "$W/build-$N.log" "a full build \(the translated code read .*ppc_runtime.h"
check "translated-facing update: every translated shard, the pack source and the PCHs compiled" \
    test "$(compiled translated)" = 10 -a "$(compiled modextra)" = 1
check "translated-facing update: the game has the new header's value" test "$(game)" = "v2 109 70 3"
check "translated-facing update: another translated ABI" test "$(sed -n 's/^translated_abi=//p' "$MDIR/bin/kartframe.build.txt")" != "$ABI1"
# without the record: ninja alone sees nothing (the kit's mtimes are the tarball's), the old objects stay
cmake -DKIT="$KIT" -DWORKSPACE="$HOMEDIR/mods/$ID/build" -DBUILD="$W/ninja-only" -DTOOLCHAIN="$W/tc" -DJOBS=4 -DPROFILE=deluxe_x \
    -P "$KIT/kitbuild.cmake" > /dev/null 2>&1
ninja -C "$W/ninja-only" > "$W/ninja-only.log" 2>&1
check "the old way (ninja alone) keeps stale translated objects" bash -c "! grep -qE '\] translated ' '$W/ninja-only.log' && [ \"\$('$W/ninja-only/kartframe')\" = 'v2 73 70 3' ]"

# ---- a new header named like one the translated code read (it could shadow it)
put "$KIT/include/vr/abi_bridge.h" '#pragma once'; kit_seal > /dev/null
check "shadowing header: a full build" bash -c "build() { :; }; true" && build
check "shadowing header: says why" has "$W/build-$N.log" "a full build \(the kit has a new vr/abi_bridge.h"
rm -f "$KIT/include/vr/abi_bridge.h"; kit_seal > /dev/null; build

# ---- an unfinished build for another kit, and a tree without a record (built before this change)
echo 0000 > "$BLD/building-for"
check "unfinished build for another kit: a full build" bash -c "true" && build
check "unfinished build for another kit: says so" has "$W/build-$N.log" "an unfinished build for another kit"
rm -f "$BLD/compiled.record"
build
check "no record: a full build" has "$W/build-$N.log" "no record of what the compiled code was built from"

# ---- the new build waits while the pack's game runs
KF_TEST_SLEEP=20 "$MDIR/bin/kartframe" > /dev/null &
GPID=$!
sleep 0.5
OLD=$(sha256sum < "$MDIR/bin/kartframe")
kit_files 3 v3; kit_seal > /dev/null
check "while the game runs: builds" build
check "while the game runs: the new build waits in bin.next" bash -c "[ -x '$MDIR/bin.next/kartframe' ] && [ \"\$(sha256sum < '$MDIR/bin/kartframe')\" = '$OLD' ]"
check "while the game runs: logged" has "$W/build-$N.log" "the new one waits in .*bin.next"
kill "$GPID" 2> /dev/null; wait "$GPID" 2> /dev/null
check "after the game: the next build call swaps it in" build
check "after the game: bin has the new build, bin.next is gone" bash -c "[ ! -e '$MDIR/bin.next' ] && [ \"\$('$MDIR/bin/kartframe')\" = 'v3 109 70 3' ]"

echo
[ $fails = 0 ] && { echo "all passed"; rm -rf "$W"; } || { echo "$fails failed (work dir $W)"; exit 1; }
