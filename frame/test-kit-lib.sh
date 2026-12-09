# Shared by frame/test-relink.sh and frame/test-app-update.sh (sourced, not run): the host's clang as the
# toolchain, a stand-in translator, small kits in the release's shape (kit_files, kit_seal), and for the desktop
# end-to-end parts an unpacked release (release), install.sh as a user runs it (install_release), a start from
# Steam's shortcut through kartframe.sh (launch) and the Mods helper (mods).
# The caller sets REPO, W (an empty work dir), check/has, and for the end-to-end helpers TOOL (a built
# kartframe-mods), APP, KFH and XDG.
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
    if (const char* f = std::getenv("KF_TEST_WAIT_GONE")) while (access(f, F_OK) == 0) usleep(100000);
    if (const char* f = std::getenv("KF_TEST_RESTART_ONCE")) if (std::remove(f) == 0) return 75;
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

# ---- the desktop end-to-end parts ---------------------------------------------------------------------
release() {  # <dir> SCALE ONBOARD [VERSION]: an unpacked release, as release.sh lays out the parts install.sh and the wrapper read
    local R=$1
    rm -rf "$R"; mkdir -p "$R/tools" "$R/mods" "$R/translator" "$R/toolchain/bin" "$R/kit/bin"
    cp "$REPO/frame/setup.sh" "$REPO/frame/kartframe.sh" "$REPO/frame/install.sh" "$REPO/frame/Config.frame.toml" "$REPO/frame/steam-cef.py" "$R/"
    cp "$REPO/frame/tools/vrtiming.py" "$REPO/frame/tools/session-report.py" "$REPO/frame/tools/crash-report.py" "$R/tools/"
    cp "$REPO/frame/mods/catalog.json" "$R/mods/"
    echo "${4:-test}" > "$R/VERSION"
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
