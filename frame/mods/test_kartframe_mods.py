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
dx = packs["deluxe-x"]["editions"]
check("Deluxe editions: Purple, Purple Lite, Blue, Red, Green", [e["id"] for e in dx] == ["purple", "purple-lite", "blue", "red", "green"])
check("Purple comes from its entry: source, size, xml, options, version",
      dx[0]["install"] == {"type": "gdrive", "file_id": "1S2tBeXvTNEibDfD46-IJiLubc1cRwamJ"} and dx[0]["size"] == 5635584227
      and dx[0]["layout"]["riivolution"]["xml"] == "riivolution/Deluxe.xml"
      and dx[0]["layout"]["riivolution"]["options"][0]["section"] == "MKW Deluxe" and dx[0]["version"] == "2026-02-08")
check("disc editions are add-from-file only, without Riivolution", all(e["install"]["type"] == "link" and e["layout"]["riivolution"] is None for e in dx[2:]))
check("edition tooltips say unverified", all("unverified" in e["tooltip"] for e in dx))
rr = packs["retro-rewind"]["editions"][0]
check("Retro Rewind: the feed, the layout's xml, the entry's options and size",
      rr["install"] == {"type": "retro_rewind_feed"} and rr["layout"]["riivolution"]["xml"] == "xml/RetroRewind6.xml"
      and rr["layout"]["riivolution"]["options"][0]["option"] == "Pack" and rr["size"] == 1939393404)
km.MODS.mkdir(parents=True)
bumped = dict(km.read_json(km.BUNDLED_CATALOG)["mods"][1], size=6000000000, updated="2026-12-01")
(km.MODS / "catalog-cache.json").write_text(json.dumps({"schema": 1, "mods": [
    bumped,
    {"id": "other-zip", "name": "Other", "game_ids": ["RMCP01"], "kind": "riivolution", "source": {"type": "https", "url": "https://example.invalid/o.zip"}, "xml": "riivolution/O.xml"},
    {"id": "ntsc-zip", "name": "NTSC", "game_ids": ["RMCE01"], "kind": "riivolution", "source": {"type": "link"}}],
    "native": {"kartframe": {"schema": 1, "packs": [
        {"id": "other-pack", "name": "Other", "game_id": "RMCP01", "layout": {"code_pul": "o/Code.pul"}, "editions": [{"id": "default", "name": "Other", "entry": "other-zip"}]},
        {"id": "ntsc-pack", "name": "NTSC", "game_id": "RMCP01", "layout": {"code_pul": "n/Code.pul"}, "editions": [{"id": "default", "name": "NTSC", "entry": "ntsc-zip"}]},
        {"id": "e-pack", "name": "E", "game_id": "RMCE01", "layout": {"code_pul": "e/Code.pul", "riivolution": None}, "editions": [{"id": "default", "name": "E"}]}]}}}))
packs = km.load_catalog(live=True)
check("a live list adds packs and keeps the bundled ones", {"retro-rewind", "deluxe-x", "other-pack"} <= set(packs))
check("a live entry bump reaches the bundled pack", packs["deluxe-x"]["editions"][0]["size"] == 6000000000
      and packs["deluxe-x"]["editions"][0]["version"] == "2026-12-01")
check("no pack for an entry without PAL, nor for another disc", "ntsc-pack" not in packs and "e-pack" not in packs)
(km.MODS / "catalog-cache.json").write_text(json.dumps({"schema": 1, "mods": [], "native": {"kartframe": {"schema": 2, "packs": []}}}))
check("a newer native schema is ignored", {"retro-rewind", "deluxe-x"} <= set(km.load_catalog(live=True)))
packs = km.load_catalog(live=False)

# The progress line: "<percent> <stage> <text>", always a number first
check("download text in the total's unit", km.download_text(1_200_000_000, 5_600_000_000) == "Downloading · 1.2 of 5.6 GB"
      and km.download_text(40_000_000, 940_000_000) == "Downloading · 40 of 940 MB")
_progress = km.progress
km.MODS.mkdir(parents=True, exist_ok=True)
(km.MODS / "p").mkdir(exist_ok=True)
_progress("p", 21, "download", km.download_text(1_200_000_000, 5_600_000_000))
check("the progress file starts with the percentage", (km.MODS / "p" / "progress").read_text().split(" ", 2)[:2] == ["21", "download"])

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

# Add from file, then Update: a pack from the player's own file is never replaced by a download
def fake_build(pack_id):
    (km.MODS / pack_id / "bin").mkdir(parents=True, exist_ok=True)
    (km.MODS / pack_id / "bin" / "kartframe").write_text("")
km.build = fake_build
disc = TMP / "blue-files"
(disc / "files" / "Binaries").mkdir(parents=True)
(disc / "files" / "Binaries" / "Code.pul").write_bytes(pul())
(disc / "riivolution").mkdir()
rc = km.run_job("add", "deluxe-x", "blue", str(disc))
st = km.read_json(km.MODS / "deluxe-x" / "state.json", {})
check("add from file: a disc edition installs", rc == 0 and st.get("edition") == "blue" and st.get("version") == "local")
rc = km.run_job("update", "deluxe-x", None, None)
check("a pack from the player's file offers no Update", not any(x["update"] for x in km.status()["packs"]))
check("update leaves a pack from the player's file as it is", rc == 0 and not (km.MODS / "deluxe-x" / "error").exists()
      and km.read_json(km.MODS / "deluxe-x" / "state.json", {}).get("installed") == st.get("installed"))
rrf = TMP / "rr-files"
(rrf / "RetroRewind6" / "Binaries").mkdir(parents=True)
(rrf / "RetroRewind6" / "Binaries" / "Code.pul").write_bytes(pul())
(rrf / "RetroRewind6" / "xml").mkdir()
(rrf / "RetroRewind6" / "xml" / "RetroRewind6.xml").write_text("<wiidisc/>")
(rrf / "RetroRewind6" / "version.txt").write_text("6.13.5\n")
(rrf / "riivolution").mkdir()
rc = km.run_job("add", "retro-rewind", None, str(rrf))
check("Retro Rewind from a folder keeps its own version", rc == 0 and km.read_json(km.MODS / "retro-rewind" / "state.json", {}).get("version") == "6.13.5")
st = km.read_json(km.MODS / "retro-rewind" / "state.json", {})
km.write_atomic(km.MODS / "retro-rewind" / "state.json", json.dumps(dict(st, release="2026-01-01")))
rr_status = next(x for x in km.status()["packs"] if x["id"] == "retro-rewind")
check("an older release than the entry's offers Update", rr_status["update"] is True)
km.write_atomic(km.MODS / "retro-rewind" / "state.json", json.dumps(dict(st, release="2026-11-06")))
check("the entry's release offers no Update", next(x for x in km.status()["packs"] if x["id"] == "retro-rewind")["update"] is False)
km.remove("retro-rewind")
import shutil  # noqa: E402
shutil.rmtree(km.MODS / "deluxe-x")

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
