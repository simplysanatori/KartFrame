#!/usr/bin/env python3
"""Offline tests for kartframe_mods.py (no network, no build): python3 -I frame/mods/test_kartframe_mods.py"""
import json
import os
import struct
import sys
import tempfile
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
TMP = Path(tempfile.mkdtemp(prefix="kf-mods-test-"))
os.environ.update(KARTFRAME_HOME=str(TMP / "home"), KARTFRAME_MODS_OFFLINE="1", KARTFRAME_KIT=str(TMP / "kit"))
sys.path.insert(0, str(HERE))
import kartframe_mods as km  # noqa: E402

fails = 0


def check(name, cond):
    global fails
    print(("ok   " if cond else "FAIL ") + name)
    fails += 0 if cond else 1


def raises(fn):
    try:
        fn()
    except km.ModError:
        return True
    return False


def pul(code_size=0x100, bss=0x40, version=3, chunks=(True, True, True, True)):
    kamek = struct.pack(">4I", 0x4B616D65, 0x6B000000 | version, bss, code_size) + bytes(0x10 + code_size)
    sizes = [len(kamek) if c else 0 for c in chunks]
    return struct.pack(">4I", *sizes) + b"".join(kamek for c in chunks if c)


# The bundled list is the floor; a live list (here its cached copy) adds and replaces by id.
packs = km.load_catalog(live=False)
check("bundled catalogue: Retro Rewind and Deluxe", {"retro-rewind", "deluxe-x"} <= set(packs))
check("Deluxe editions: Purple, Purple Lite, Blue, Red, Green",
      [e["id"] for e in packs["deluxe-x"]["editions"]] == ["purple", "purple-lite", "blue", "red", "green"])
check("disc editions are add-from-file only", all(e["install"]["type"] == "link" for e in packs["deluxe-x"]["editions"][2:]))
check("edition tooltips say unverified", all("unverified" in e["tooltip"] for e in packs["deluxe-x"]["editions"]))
km.MODS.mkdir(parents=True)
(km.MODS / "catalog-cache.json").write_text(json.dumps({"mods": [
    {"id": "other", "name": "Other", "game_ids": ["RMCP01"], "native": {"kartframe": {"profile": "other-pack"}}},
    {"id": "ntsc", "name": "NTSC only", "game_ids": ["RMCE01"], "native": {"kartframe": {"profile": "ntsc-pack"}}},
    {"id": "plain", "name": "No native block", "game_ids": ["RMCP01"]}]}))
packs = km.load_catalog(live=True)
check("a live list without KartFrame entries keeps the bundled ones", {"retro-rewind", "deluxe-x", "other-pack"} <= set(packs))
check("only PAL entries with native.kartframe", "ntsc-pack" not in packs and "plain" not in packs)

# Code.pul checks
p = TMP / "Code.pul"
p.write_bytes(pul())
check("a combined Kamek v3 Code.pul passes", km.check_code_pul(p) == (0x100, 0x40, 3))
p.write_bytes(pul(chunks=(False, True, True, True)))
check("no PAL chunk is refused", raises(lambda: km.check_code_pul(p)))
p.write_bytes(pul(code_size=0x1FFF00, bss=0x1000))
check("code past the 2 MiB module window is refused", raises(lambda: km.check_code_pul(p)))
p.write_bytes(b"\0" * 64)
check("not Kamek is refused", raises(lambda: km.check_code_pul(p)))

# Zip extraction: no paths outside, no links, apps/ never kept
z = TMP / "pack.zip"
with zipfile.ZipFile(z, "w") as f:
    f.writestr("mkwdx/Binaries/Code.pul", pul())
    f.writestr("riivolution/Deluxe.xml", "<wiidisc/>")
    f.writestr("apps/riivolution/boot.dol", "x")
    f.writestr("../evil.txt", "x")
    f.writestr("/abs.txt", "x")
    link = zipfile.ZipInfo("mkwdx/link")
    link.external_attr = 0o120777 << 16
    f.writestr(link, "/etc/passwd")
dest = TMP / "sd"
dest.mkdir()
edition = packs["deluxe-x"]["editions"][0]
km.progress = lambda *a: None
km.unpack_archive("deluxe-x", edition, z, dest)
got = sorted(str(q.relative_to(dest)) for q in dest.rglob("*") if q.is_file() or q.is_symlink())
check("zip: only the pack's folders, no apps/, no escapes, no links", got == ["mkwdx/Binaries/Code.pul", "riivolution/Deluxe.xml"])
check("zip: nothing written outside", not (TMP / "evil.txt").exists())

# The descriptor setup.sh reads
km.write_descriptor(packs["deluxe-x"], edition, "10.0")
d = (km.MODS / "deluxe-x" / "profile.yml").read_text()
check("descriptor: overlay and Riivolution option", "overlay_root: ../sd" in d and 'xml: "riivolution/Deluxe.xml"' in d and "choice: 1" in d)
check("descriptor: online-only code writes", '- "0x800EDE84+76"' in d and "enable_retro_wfc: false" in d)

# Choosing the game, removing a pack, the status file
check("select refuses a pack that is not built", raises(lambda: km.select("deluxe-x")))
(km.MODS / "deluxe-x" / "bin").mkdir(parents=True)
(km.MODS / "deluxe-x" / "bin" / "kartframe").write_text("")
km.select("deluxe-x")
check("select writes mods/selected", km.selected() == "deluxe-x")
km.link_saves("deluxe-x", km.MODS / "deluxe-x" / "sd")
(km.SAVES / "deluxe-x" / "save.bin").write_text("keep")
km.write_status()
s = (km.MODS / "status.toml").read_text()
check("status.toml names the choice and the packs", 'selected = "deluxe-x"' in s and 'id = "retro-rewind"' in s and "direct = false" in s)
km.remove("deluxe-x")
check("remove deletes the pack and keeps its saves", not (km.MODS / "deluxe-x").exists() and (km.SAVES / "deluxe-x" / "save.bin").exists())
check("removing the chosen pack starts the base game", km.selected() == "base")

print()
print("all passed" if fails == 0 else f"{fails} failed")
sys.exit(1 if fails else 0)
