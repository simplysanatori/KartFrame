#!/usr/bin/env python3
"""KartFrame's Mods page backend: installs, updates and removes Pulsar packs (Retro Rewind, Mario Kart
Wii Deluxe, ...) and picks which game starts. The menu runs it; nothing here is needed to play the base game.

  kartframe_mods.py catalog                     the packs KartFrame can build (JSON)
  kartframe_mods.py status                      every pack's state, version, edition and progress (JSON)
  kartframe_mods.py install <id> [--edition E]  download, check and build a pack (a detached job)
  kartframe_mods.py add <id> <file> [--edition E]
                                                the same from the player's own file: a Riivolution zip or
                                                folder, or their own disc image (only the pack's files are kept)
  kartframe_mods.py update <id>                 newer pack files; a new Code.pul is built again
  kartframe_mods.py remove <id>                 deletes mods/<id> (saves stay in mod-saves/<id>)
  kartframe_mods.py select <id|base>            which game starts next (kartframe.sh reads it)
  kartframe_mods.py cancel <id>                 stops a running job

Layout under $KARTFRAME_HOME/mods/<id>/: profile.yml (the pack descriptor setup.sh --profile reads),
state.json (what is installed), sd/ (the pack, as on a Riivolution SD card), build/ and bin/ (setup.sh),
progress ("<percent> <stage> <text>") and job.json while a job runs, error after a failed one. The pack's
Riivolution save folder is a link to $KARTFRAME_HOME/mod-saves/<id>, so removing a pack keeps its saves.

The catalogue is the shared GameCube/Wii list (simplysanatori/gc-wii-game-fixes, catalog/mods.json):
a bundled copy beside this file and one live fetch per run. KartFrame lists the packs of its top-level
native.kartframe block, which name their editions' entries. Pack files are only ever downloaded from
where the catalogue's entries point; KartFrame never bundles or hosts them. Downloads are untrusted
data: extracted with path checks into their own empty folder, never executed.
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import time
import urllib.parse
import urllib.request
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
APP = HERE.parent                      # frame/ in a checkout, the installed app folder in a release
HOME = Path(os.environ.get("KARTFRAME_HOME", Path.home() / ".local/share/KartFrame"))
MODS = HOME / "mods"
SAVES = HOME / "mod-saves"
CATALOG_URL = os.environ.get(
    "KARTFRAME_CATALOG_URL",
    "https://raw.githubusercontent.com/simplysanatori/gc-wii-game-fixes/main/catalog/mods.json")
BUNDLED_CATALOG = HERE / "catalog.json"
GAME_ID = "RMCP01"
NATIVE_SCHEMA = 1  # native.kartframe.schema this app reads
USER_AGENT = "KartFrame-Mods/1"
RR_FEED = "https://update.rwfc.net/RetroRewind/"
RR_OLD_HOST, RR_NEW_HOST = "http://update.rwfc.net:8000/", "https://update.rwfc.net/"
MODULE_WINDOW = 0x200000               # the Kamek module window above MEM1 (runtime/src/memory.cpp)
ALLOWED_HOSTS = {"update.rwfc.net", "cdn.update.rwfc.net", "raw.githubusercontent.com", "github.com",
                 "objects.githubusercontent.com", "release-assets.githubusercontent.com",
                 "codeload.github.com", "drive.google.com", "drive.usercontent.google.com"}
ID_RE = re.compile(r"^[a-z0-9]+(-[a-z0-9]+)*$")


class ModError(Exception):
    """A failure the Mods page shows as it is: one plain sentence."""


# ---- small helpers -------------------------------------------------------------------------------

def sha256_of(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def copy_folder(src, dest):
    """The player's pack folder, copied (a reflink where the disk can): never linked, because updates
    and the game write into the installed copy. Symlinks and the Riivolution app (apps/) are left out."""
    for item in sorted(Path(src).iterdir()):
        if item.name.lower() == "apps" or item.is_symlink():
            continue
        subprocess.run(["cp", "-R", "--reflink=auto", "--no-dereference", "--", str(item), str(dest) + "/"],
                       check=True, stdin=subprocess.DEVNULL)
    for path in Path(dest).rglob("*"):
        if path.is_symlink():
            path.unlink()


def write_atomic(path, text):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(path.name + ".tmp")
    tmp.write_text(text)
    os.replace(tmp, path)


def read_json(path, default=None):
    try:
        return json.loads(Path(path).read_text())
    except (OSError, ValueError):
        return default


def progress(pack_id, pct, stage, text):
    write_atomic(MODS / pack_id / "progress", f"{int(pct)} {stage} {text}\n")


def pid_alive(pid):
    try:
        os.kill(int(pid), 0)
        return True
    except (OSError, ValueError, TypeError):
        return False


def running_job(pack_id):
    job = read_json(MODS / pack_id / "job.json")
    return job if job and pid_alive(job.get("pid")) else None


def of_text(done, total):
    """"1.2 of 5.6 GB", "40 of 940 MB": the progress line's amount, in the total's unit."""
    if total >= 1000 ** 3:
        return f"{done / 1e9:.1f} of {total / 1e9:.1f} GB"
    return f"{done / 1e6:.0f} of {total / 1e6:.0f} MB"


def download_text(done, total):
    return f"Downloading · {of_text(done, total)}" if total else "Downloading"


def version_key(text):
    return [int(p) if p.isdigit() else 0 for p in str(text).split(".")]


def safe_member(name):
    """A zip member's path, relative and inside the destination, or None."""
    name = name.replace("\\", "/")
    if name.startswith("/") or re.match(r"^[A-Za-z]:", name):
        return None
    parts = [p for p in name.split("/") if p not in ("", ".")]
    if not parts or any(p == ".." for p in parts):
        return None
    return "/".join(parts)


def extract_zip(archive, dest, keep=lambda rel: rel, on_progress=None):
    """Extracts the members keep() maps to a path (None skips one) into dest. No links, no absolute
    paths, nothing outside dest; returns the number of files written."""
    dest = Path(dest)
    count = 0
    with zipfile.ZipFile(archive) as z:
        members = [m for m in z.infolist() if not m.is_dir()]
        for i, m in enumerate(members):
            rel = safe_member(m.filename)
            target_rel = keep(rel) if rel else None
            if not target_rel:
                continue
            if (m.external_attr >> 16) & 0o170000 == 0o120000:
                continue  # a symlink: never
            target = dest / target_rel
            if dest.resolve() not in target.resolve().parents:
                raise ModError("The download has a file outside its folder.")
            target.parent.mkdir(parents=True, exist_ok=True)
            with z.open(m) as src, open(target, "wb") as out:
                shutil.copyfileobj(src, out, 1 << 20)
            count += 1
            if on_progress and i % 50 == 0:
                on_progress(i, len(members))
    return count


# ---- network -------------------------------------------------------------------------------------

def _check_host(url):
    host = urllib.parse.urlparse(url).hostname or ""
    if urllib.parse.urlparse(url).scheme != "https" or host not in ALLOWED_HOSTS:
        raise ModError("The download address is not one this list may use.")


def fetch_text(url, timeout=20):
    _check_host(url)
    req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
    with urllib.request.urlopen(req, timeout=timeout) as reply:
        _check_host(reply.geturl())
        return reply.read(4 << 20).decode("utf-8", "replace")


def download(url, dest, on_progress=None, expect_size=None):
    """Downloads url to dest (via dest.part), following Google Drive's confirm page once or twice."""
    dest = Path(dest)
    part = dest.with_name(dest.name + ".part")
    for _ in range(3):
        _check_host(url)
        req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
        with urllib.request.urlopen(req, timeout=30) as reply:
            _check_host(reply.geturl())
            kind = reply.headers.get("Content-Type", "")
            if "text/html" in kind and "google.com" in (urllib.parse.urlparse(reply.geturl()).hostname or ""):
                url = _drive_confirm(reply.read(1 << 20).decode("utf-8", "replace"))
                continue
            total = int(reply.headers.get("Content-Length") or 0) or expect_size or 0
            done = 0
            with open(part, "wb") as out:
                while True:
                    block = reply.read(1 << 20)
                    if not block:
                        break
                    out.write(block)
                    done += len(block)
                    if on_progress:
                        on_progress(done, total)
        os.replace(part, dest)
        return dest
    raise ModError("Google Drive did not start the download.")


def _drive_confirm(html):
    for form in re.finditer(r"<form[^>]*action=\"([^\"]+)\"[^>]*>(.*?)</form>", html, re.S | re.I):
        action, body = form.group(1), form.group(2)
        if "/download" not in action:
            continue
        fields = dict(re.findall(r"<input[^>]*type=\"hidden\"[^>]*name=\"([^\"]+)\"[^>]*value=\"([^\"]*)\"", body))
        if action.startswith("/"):
            action = "https://drive.usercontent.google.com" + action
        if fields:
            return action + "?" + urllib.parse.urlencode(fields)
    low = html.lower()
    if "quota" in low or "too many users" in low:
        raise ModError("Google Drive is limiting downloads of this file today.")
    raise ModError("Google Drive did not offer the file.")


# ---- catalogue -----------------------------------------------------------------------------------

_live_catalog = None


def load_catalog(live=True):
    """The KartFrame packs. The catalogue is the shared list's catalog/mods.json: its entries ("mods") and
    the top-level native.kartframe block, whose packs name their editions' entries by id. The bundled copy
    is the floor; the live list (one fetch per run, else its cached copy) replaces entries and packs by id,
    so a list without KartFrame packs yet still updates the entries the bundled packs use."""
    global _live_catalog
    live_data = None
    if live and os.environ.get("KARTFRAME_MODS_OFFLINE") != "1":
        if _live_catalog is None:
            try:
                _live_catalog = json.loads(fetch_text(CATALOG_URL, timeout=10))
                write_atomic(MODS / "catalog-cache.json", json.dumps(_live_catalog))
            except Exception:
                _live_catalog = False
        live_data = _live_catalog or None
    if live_data is None:
        live_data = read_json(MODS / "catalog-cache.json")
    entries, natives = {}, {}
    for data in (read_json(BUNDLED_CATALOG), live_data):
        if not isinstance(data, dict):
            continue
        for entry in data.get("mods", []):
            if isinstance(entry, dict) and isinstance(entry.get("id"), str):
                entries[entry["id"]] = entry
        block = (data.get("native") or {}).get("kartframe") if isinstance(data.get("native"), dict) else None
        if isinstance(block, dict) and block.get("schema") == NATIVE_SCHEMA:
            for native in block.get("packs", []):
                if isinstance(native, dict) and isinstance(native.get("id"), str):
                    natives[native["id"]] = native
    packs = {}
    for native in natives.values():
        pack = parse_pack(native, entries)
        if pack:
            packs[pack["id"]] = pack
    return packs


def parse_pack(native, entries):
    """One native.kartframe pack. An edition with an "entry" takes its download (source), size, Riivolution
    XML and options and its version (version, else updated) from that entry; one without is added from the
    player's own file only. Only a pack-level install of type retro_rewind_feed replaces the entry's source."""
    pack_id = native.get("id")
    if not isinstance(pack_id, str) or not ID_RE.match(pack_id) or pack_id == "base":
        return None
    if native.get("game_id", GAME_ID) != GAME_ID:
        return None
    base_layout = native.get("layout") or {}
    feed = native.get("install") if (native.get("install") or {}).get("type") == "retro_rewind_feed" else None
    out = []
    for ed in native.get("editions") or []:
        if not isinstance(ed, dict) or not ID_RE.match(str(ed.get("id", ""))):
            continue
        entry = None
        if ed.get("entry") is not None:
            entry = entries.get(ed["entry"])
            if (not isinstance(entry, dict) or entry.get("kind") != "riivolution"
                    or GAME_ID not in entry.get("game_ids", [])):
                continue
        layout = dict(base_layout)
        layout.update(ed.get("layout") or {})
        if not isinstance(layout.get("code_pul"), str):
            continue
        if layout.get("riivolution", {}) is not None:
            riiv = dict(layout.get("riivolution") or {})
            root = layout.get("root", ".").strip("/") or "."
            xml = (entry or {}).get("xml")
            if "xml" not in riiv and isinstance(xml, str):
                # The entry's path is inside the download; the descriptor's is inside the pack's root.
                if root == ".":
                    riiv["xml"] = xml
                elif xml.startswith(root + "/"):
                    riiv["xml"] = xml[len(root) + 1:]
            if "options" not in riiv and entry:
                riiv["options"] = entry.get("riivolution_options") or []
            layout["riivolution"] = riiv if riiv.get("xml") else None
        install = feed or (entry or {}).get("source") or {"type": "link"}
        out.append({
            "id": ed["id"],
            "name": ed.get("name", ed["id"]),
            "tooltip": ed.get("tooltip", ""),
            "size": (entry or {}).get("size") or ed.get("size"),
            "format": ed.get("format", "riivolution"),
            "install": install,
            # Retro Rewind's version is the feed's; others are the entry's (version, else updated).
            "version": None if feed else (entry or {}).get("version") or (entry or {}).get("updated"),
            "entry": (entry or {}).get("id"),
            # The entry's release: a newer one than the installed pack's shows Update.
            "release": (entry or {}).get("version") or (entry or {}).get("updated"),
            "layout": layout,
        })
    if not out:
        return None
    first = next((entries[e["entry"]] for e in out if e["entry"]), {})
    return {
        "id": pack_id,
        "name": native.get("name") or first.get("name", pack_id),
        "homepage": first.get("homepage", ""),
        "link": native.get("link") or first.get("homepage", ""),
        "link_label": native.get("link_label", ""),
        "status": native.get("status", "testing"),
        "product": native.get("product", "pulsar"),
        "online": native.get("online"),
        "editions": out,
    }


# ---- Code.pul check ------------------------------------------------------------------------------

def check_code_pul(path):
    """Code.pul parses (Kamek v2/v3, combined or raw), has a PAL chunk, and the PAL code fits the
    module window. Returns (code_size, bss_size, kamek_version)."""
    data = Path(path).read_bytes()
    if len(data) < 0x30:
        raise ModError("The pack's Code.pul is too small.")
    chunks = []
    sizes = struct.unpack(">4I", data[:16])
    if any(sizes) and 16 + sum(sizes) == len(data):
        off = 16
        for i, size in enumerate(sizes):
            if size:
                chunks.append((i, data[off:off + size]))
                off += size
    else:
        chunks.append((0, data))
    pal = next((c for i, c in chunks if i == 0), None)
    if pal is None:
        raise ModError("The pack's Code.pul has no code for PAL Mario Kart Wii.")
    magic0, magic1, bss, code = struct.unpack(">4I", pal[:16])
    if magic0 != 0x4B616D65 or magic1 not in (0x6B000002, 0x6B000003):
        raise ModError("The pack's Code.pul is not a Pulsar/Kamek file KartFrame can build.")
    if code + bss + 0x20 > MODULE_WINDOW:
        raise ModError("The pack's code is larger than KartFrame's module space.")
    return code, bss, 2 if magic1 == 0x6B000002 else 3


# ---- the pack descriptor -------------------------------------------------------------------------

def yaml_str(value):
    return json.dumps(str(value))  # a JSON string is a valid YAML scalar


def write_descriptor(pack, edition, version):
    layout = edition["layout"]
    root = layout.get("root", ".").strip("/") or "."
    mod_root = "sd" if root == "." else f"sd/{root}"
    lines = [
        "# Written by the Mods page (frame/mods/kartframe_mods.py); read by frame/setup.sh --profile.",
        "schema_version: 1",
        f"id: {pack['id']}",
        f"name: {yaml_str(pack['name'])}",
        f"product: {pack['product']}",
        f"version: {yaml_str(version or '')}",
        f"edition: {edition['id']}",
        f"code_pul: {yaml_str('sd/' + layout['code_pul'].lstrip('/'))}",
        f"mod_root: {mod_root}",
        f"overlay_root: ../{mod_root}",
        "region: P",
        "module_guest_base: 0x81800000",
        f"module_link_base: {layout.get('module_link_base', '0x803992E0')}",
        f"requires_game_id: {GAME_ID}",
        f"enable_retro_wfc: {'true' if pack.get('online') == 'retro-wfc' and layout.get('retro_wfc_payload') else 'false'}",
    ]
    if pack.get("online") == "retro-wfc" and layout.get("retro_wfc_payload"):
        lines.append(f"retro_wfc_payload: {yaml_str(layout['retro_wfc_payload'])}")
    writes = [w for w in layout.get("online_only_code_writes") or [] if re.fullmatch(r"0x[0-9A-Fa-f]{8}(\+[0-9]+)?", str(w))]
    if writes:
        lines.append("online_only_code_writes:")
        lines += [f"  - {yaml_str(w)}" for w in writes]
    riiv = layout.get("riivolution")
    if riiv and riiv.get("xml"):
        lines += ["riivolution:", f"  xml: {yaml_str(riiv['xml'])}"]
        if riiv.get("options"):
            lines.append("  options:")
            for o in riiv["options"]:
                lines += [f"    - section: {yaml_str(o.get('section', ''))}",
                          f"      option: {yaml_str(o['option'])}",
                          f"      choice: {int(o.get('choice', 0))}"]
    write_atomic(MODS / pack["id"] / "profile.yml", "\n".join(lines) + "\n")


def link_saves(pack_id, sd):
    """The pack's Riivolution save folder lives outside mods/<id>, so Remove keeps it."""
    keep = SAVES / pack_id
    keep.mkdir(parents=True, exist_ok=True)
    link = Path(sd) / "riivolution" / "save"
    link.parent.mkdir(parents=True, exist_ok=True)
    if link.is_symlink() or not link.exists():
        if link.is_symlink():
            link.unlink()
        link.symlink_to(keep)


# ---- getting a pack ------------------------------------------------------------------------------

def rr_feed(stage_cb):
    install = fetch_text(RR_FEED + "RetroRewindInstall.txt").strip().splitlines()[0].strip()
    versions, deletions = [], []
    for line in fetch_text(RR_FEED + "RetroRewindVersion.txt").splitlines():
        parts = line.strip().split(" ", 3)
        if len(parts) == 4 and re.match(r"^\d+(\.\d+)+$", parts[0]):
            versions.append((parts[0], parts[1].replace(RR_OLD_HOST, RR_NEW_HOST)))
    for line in fetch_text(RR_FEED + "RetroRewindDelete.txt").splitlines():
        parts = line.strip().split(" ", 1)
        if len(parts) == 2 and re.match(r"^\d+(\.\d+)+$", parts[0]):
            deletions.append((parts[0], parts[1].strip()))
    return install.replace(RR_OLD_HOST, RR_NEW_HOST), versions, deletions


def rr_relative(path, root):
    rel = safe_member(path)
    if not rel or not rel.startswith(root + "/"):
        return None
    return rel


def get_retro_rewind(pack_id, edition, sd, work, installed_version):
    """Upstream's RetroRewindPack.kt: the full zip when nothing is installed, then every newer update,
    each followed by the deletions of its version. Only the RetroRewind6/ tree is kept."""
    root = edition["layout"].get("root", "RetroRewind6")
    progress(pack_id, 1, "download", "Checking Retro Rewind's server")
    install_url, versions, deletions = rr_feed(None)
    have = installed_version
    if not have:
        zip_path = work / "full.zip"
        download(install_url, zip_path, lambda d, t: progress(
            pack_id, 1 + (30 * d // t if t else 0), "download", download_text(d, t)),
            expect_size=edition.get("size"))
        progress(pack_id, 31, "unpack", "Unpacking")
        n = extract_zip(zip_path, sd, lambda rel: rr_relative(rel, root))
        zip_path.unlink()
        if n == 0:
            raise ModError("The Retro Rewind download has no RetroRewind6 folder.")
        have = (Path(sd) / root / "version.txt").read_text().strip() if (Path(sd) / root / "version.txt").exists() else None
        if not have:
            raise ModError("The Retro Rewind download has no version.")
    for version, url in sorted(versions, key=lambda v: version_key(v[0])):
        if version_key(version) <= version_key(have):
            continue
        progress(pack_id, 33, "download", f"Downloading update {version}")
        upd = work / f"update-{version}.zip"
        download(url, upd)
        extract_zip(upd, sd, lambda rel: rr_relative(rel, root))
        upd.unlink()
        for dv, path in deletions:
            if version_key(have) < version_key(dv) <= version_key(version):
                rel = rr_relative(path, root)
                if rel:
                    target = Path(sd) / rel
                    if target.is_file() or target.is_symlink():
                        target.unlink()
                    elif target.is_dir():
                        shutil.rmtree(target)
        have = version
        write_atomic(Path(sd) / root / "version.txt", version + "\n")
    return have


def get_archive(pack_id, edition, sd, work):
    src = edition["install"]
    kind = src.get("type")
    if kind == "https":
        url = src["url"]
    elif kind == "gdrive":
        url = f"https://drive.usercontent.google.com/download?id={src['file_id']}&export=download&confirm=t"
    else:
        raise ModError("This pack has no direct download. Get it from its page, then use Add from file.")
    zip_path = work / "pack.zip"
    download(url, zip_path, lambda d, t: progress(
        pack_id, 1 + (30 * d // t if t else 0), "download", download_text(d, t)),
        expect_size=edition.get("size"))
    if edition.get("sha256"):
        progress(pack_id, 31, "check", "Checking the download")
        if sha256_of(zip_path) != edition["sha256"].lower():
            raise ModError("The download does not match the catalogue's checksum.")
    unpack_archive(pack_id, edition, zip_path, sd)
    zip_path.unlink()


def unpack_archive(pack_id, edition, archive, sd):
    """A Riivolution zip: the folders the pack's XML uses, never the Riivolution app (apps/)."""
    progress(pack_id, 32, "unpack", "Unpacking")
    keep_top = set(edition["layout"].get("keep", []))

    def keep(rel):
        top = rel.split("/")[0]
        if top.lower() == "apps":
            return None
        return rel if not keep_top or top in keep_top else None
    if extract_zip(archive, sd, keep) == 0:
        raise ModError("The file has none of the pack's folders.")


def get_disc_image(pack_id, edition, image, sd, work):
    """The player's own pre-patched disc image: only the pack's files are kept, the Pulsar Binaries
    folder and the files that differ from the PAL disc, never main.dol, the REL or other disc data."""
    nod = Path(os.environ.get("KARTFRAME_NODTOOL", "")) if os.environ.get("KARTFRAME_NODTOOL") else find_nodtool()
    progress(pack_id, 2, "unpack", "Reading the disc image")
    ext = work / "disc"
    subprocess.run([str(nod), "extract", "-q", str(image), str(ext)], check=True)
    files = ext / "files" if (ext / "files").is_dir() else ext / "DATA" / "files"
    clean = HOME / "game" / "DATA" / "files"
    if not (files / "Binaries" / "Code.pul").is_file():
        raise ModError("That disc image has no Pulsar pack (no Binaries/Code.pul).")
    root = Path(sd) / edition["layout"].get("root", "files")
    kept = 0
    for path in sorted(files.rglob("*")):
        if not path.is_file() or path.is_symlink():
            continue
        rel = path.relative_to(files).as_posix()
        top = rel.split("/")[0]
        if top in ("rel",) or rel.endswith(".dol"):
            continue  # disc code: never kept
        theirs = clean / rel
        if top != "Binaries" and theirs.is_file() and theirs.stat().st_size == path.stat().st_size \
                and sha256_of(theirs) == sha256_of(path):
            continue  # unchanged from the player's PAL disc
        target = root / rel
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.move(str(path), target)
        kept += 1
    shutil.rmtree(ext)
    add_pal_names(root, clean)
    return kept


# A US disc's localised files and the PAL names the PAL game asks for (UNVERIFIED against Pulsar's own
# loader: it opens the region's names, so a PAL build would read the unmodded PAL menus without these).
US_TO_PAL_SUFFIX = {"U": ("E", "G", "I"), "M": ("S",), "Q": ("F",)}
US_TO_PAL_STRAP = {"English.szs": ("English.szs", "German.szs", "Italian.szs"),
                   "Spanish_US.szs": ("Spanish_EU.szs",), "French.szs": ("French.szs",)}


def add_pal_names(root, clean):
    for path in list(Path(root).rglob("*_[UMQ].szs")):
        stem, suffix = path.name[:-6], path.name[-5]
        for pal in US_TO_PAL_SUFFIX[suffix]:
            twin = path.with_name(f"{stem}_{pal}.szs")
            if not twin.exists() and (clean / twin.relative_to(root)).is_file():
                os.link(path, twin)
    us = Path(root) / "Boot" / "Strap" / "us"
    if us.is_dir():
        eu = Path(root) / "Boot" / "Strap" / "eu"
        eu.mkdir(parents=True, exist_ok=True)
        for name, pals in US_TO_PAL_STRAP.items():
            for pal in pals:
                if (us / name).is_file() and not (eu / pal).exists():
                    os.link(us / name, eu / pal)


def kit_fingerprint():
    """The installed kit's fingerprint (setup.sh builds against it), None when there is no kit."""
    kit = Path(os.environ.get("KARTFRAME_KIT", APP / "kit")) / "kit.json"
    try:
        return json.loads(kit.read_text()).get("fingerprint")
    except (OSError, ValueError):
        return None


def find_nodtool():
    for c in [Path(os.environ.get("KARTFRAME_CACHE", Path.home() / ".cache/kartframe")) / "nodtool"]:
        found = sorted(c.glob("*/nodtool"))
        if found:
            return found[-1]
    raise ModError("nodtool is missing; run the first setup again.")


# ---- jobs ----------------------------------------------------------------------------------------

def start_job(action, pack_id, extra):
    """Runs the work in a process of its own session, so closing the menu or the game does not stop it."""
    if running_job(pack_id):
        raise ModError("A job for this pack is already running.")
    mdir = MODS / pack_id
    mdir.mkdir(parents=True, exist_ok=True)
    (mdir / "error").unlink(missing_ok=True)
    progress(pack_id, 0, "start", "Starting")
    log = open(mdir / "job.log", "ab")
    proc = subprocess.Popen([sys.executable, "-I", str(Path(__file__).resolve()), "job", action, pack_id] + extra,
                            stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT,
                            start_new_session=True, env=os.environ.copy())
    write_atomic(mdir / "job.json", json.dumps({"pid": proc.pid, "action": action, "started": int(time.time())}))
    write_status()
    return proc.pid


def run_job(action, pack_id, edition_id, source_file):
    mdir = MODS / pack_id
    state = read_json(mdir / "state.json", {})
    try:
        packs = load_catalog()
        pack = packs.get(pack_id)
        if pack is None:
            raise ModError("This pack is not in the catalogue.")
        edition_id = edition_id or state.get("edition") or pack["editions"][0]["id"]
        edition = next((e for e in pack["editions"] if e["id"] == edition_id), None)
        if edition is None:
            raise ModError("This edition is not in the catalogue.")
        changed_edition = state.get("edition") not in (None, edition_id)
        sd = mdir / "sd"
        mdir.mkdir(parents=True, exist_ok=True)
        work = Path(tempfile.mkdtemp(prefix="work-", dir=mdir))
        try:
            old_pul = state.get("code_pul_sha256")
            version = state.get("version")
            if action == "remove":
                return remove(pack_id)
            feed = edition["install"].get("type") == "retro_rewind_feed"
            # Only a download the catalogue can fetch is replaced; a pack from the player's own file stays.
            newer = (action == "update" and not feed and edition["install"].get("type") != "link"
                     and bool(edition.get("version")) and edition.get("version") != version)
            if changed_edition or action == "add" or not sd.is_dir() or newer:
                # A new tree, swapped in once it is complete; the build tree stays for reuse.
                staging = mdir / "sd.new"
                shutil.rmtree(staging, ignore_errors=True)
                staging.mkdir()
                if action == "add":
                    src = Path(source_file)
                    if src.is_dir():
                        progress(pack_id, 5, "copy", "Copying the pack")
                        copy_folder(src, staging)
                    elif zipfile.is_zipfile(src):
                        unpack_archive(pack_id, edition, src, staging)
                    else:
                        get_disc_image(pack_id, edition, src, staging, work)
                    version = edition.get("version") or "local"
                    if feed:  # Retro Rewind's files say their own version; the feed updates from there
                        vfile = staging / (edition["layout"].get("root", ".").strip("/") or ".") / "version.txt"
                        found = vfile.read_text().strip() if vfile.is_file() else ""
                        version = found if re.fullmatch(r"\d+(\.\d+)+", found) else None
                elif feed:
                    version = get_retro_rewind(pack_id, edition, staging, work, None)
                else:
                    get_archive(pack_id, edition, staging, work)
                    version = edition.get("version")
                verify(pack_id, edition, staging)
                shutil.rmtree(sd, ignore_errors=True)
                os.replace(staging, sd)
            elif feed:
                version = get_retro_rewind(pack_id, edition, sd, work, version)
            code = verify(pack_id, edition, sd)
            link_saves(pack_id, sd)
            write_descriptor(pack, edition, version)
            new_pul = sha256_of(sd / edition["layout"]["code_pul"].lstrip("/"))
            binary = mdir / "bin" / "kartframe"
            # A build is needed for new code, a changed descriptor or another kit (an app update);
            # Purple and Purple Lite share their Code.pul, so a switch between them is files only.
            built_for = (mdir / "bin" / "kartframe.fingerprint")
            stale_kit = kit_fingerprint() not in (None, built_for.read_text().strip() if built_for.is_file() else None)
            if (new_pul != old_pul or not binary.is_file() or stale_kit
                    or sha256_of(mdir / "profile.yml") != state.get("descriptor_sha256")):
                build(pack_id)
            else:
                progress(pack_id, 100, "done", "Ready (no new code)")
            # A pack from the player's own file has no release: Update is not offered for it.
            release = None if action == "add" or (action == "update" and not state.get("release")) else edition.get("release")
            state = {"id": pack_id, "name": pack["name"], "edition": edition_id, "version": version, "release": release,
                     "code_pul_sha256": new_pul, "code_size": code[0], "kamek": code[2],
                     "descriptor_sha256": sha256_of(mdir / "profile.yml"),
                     "build": (mdir / "bin" / "kartframe.build.txt").read_text() if (mdir / "bin" / "kartframe.build.txt").exists() else "",
                     "installed": int(time.time())}
            write_atomic(mdir / "state.json", json.dumps(state, indent=1))
            progress(pack_id, 100, "done", "Ready")
        finally:
            shutil.rmtree(work, ignore_errors=True)
            shutil.rmtree(mdir / "sd.new", ignore_errors=True)
    except (ModError, subprocess.CalledProcessError, OSError, zipfile.BadZipFile) as e:
        text = str(e) if isinstance(e, ModError) else {
            subprocess.CalledProcessError: "The build failed; the log is in the pack's folder.",
            zipfile.BadZipFile: "That file is not a zip KartFrame can read.",
        }.get(type(e), f"Could not finish: {e.strerror if isinstance(e, OSError) and e.strerror else e}")
        write_atomic(mdir / "error", text + "\n")
        progress(pack_id, 0, "failed", text)
        return 1
    finally:
        (mdir / "job.json").unlink(missing_ok=True)
        try:
            write_status()
        except OSError:
            pass
    return 0


def verify(pack_id, edition, sd):
    progress(pack_id, 36, "check", "Checking the pack")
    layout = edition["layout"]
    pul = Path(sd) / layout["code_pul"].lstrip("/")
    if not pul.is_file():
        raise ModError("The pack has no Code.pul where the catalogue says.")
    code = check_code_pul(pul)
    riiv = layout.get("riivolution") or {}
    if riiv.get("xml"):
        root = Path(sd) / (layout.get("root", ".").strip("/") or ".")
        if not (root / riiv["xml"]).is_file():
            raise ModError("The pack has no Riivolution file where the catalogue says.")
    return code


def build(pack_id):
    """frame/setup.sh --profile: translate and compile; it keeps the progress file current."""
    progress(pack_id, 38, "translate", "Translating")
    env = os.environ.copy()
    env["KARTFRAME_HOME"] = str(HOME)
    env["KARTFRAME_PROGRESS"] = str(MODS / pack_id / "progress")
    setup = Path(os.environ.get("KARTFRAME_SETUP", APP / "setup.sh"))
    with open(MODS / pack_id / "build.log", "wb") as log:
        subprocess.run(["nice", "-n", "5", "bash", str(setup), "--profile", pack_id], check=True,
                       stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT, env=env)


def remove(pack_id):
    mdir = MODS / pack_id
    if not ID_RE.match(pack_id) or not mdir.is_dir():
        return 0
    if selected() == pack_id:
        select("base")
    # The save folder is a link to mod-saves/<id>: rmtree removes the link, never its target.
    shutil.rmtree(mdir)
    return 0


# ---- what starts ---------------------------------------------------------------------------------

def selected():
    try:
        value = (MODS / "selected").read_text().strip()
    except OSError:
        return "base"
    return value if value == "base" or (ID_RE.match(value) and (MODS / value / "bin" / "kartframe").is_file()) else "base"


def select(pack_id):
    if pack_id != "base" and not (MODS / pack_id / "bin" / "kartframe").is_file():
        raise ModError("That pack is not installed.")
    write_atomic(MODS / "selected", pack_id + "\n")


def status():
    packs = load_catalog(live=os.environ.get("KARTFRAME_MODS_STATUS_LIVE") == "1")
    ids = list(packs)
    if MODS.is_dir():
        ids += sorted(p.name for p in MODS.iterdir() if p.is_dir() and ID_RE.match(p.name) and p.name not in packs)
    out = {"selected": selected(), "packs": []}
    for pack_id in ids:
        mdir = MODS / pack_id
        state = read_json(mdir / "state.json", {})
        prog = (mdir / "progress").read_text().split(" ", 2) if (mdir / "progress").exists() else []
        job = running_job(pack_id)
        installed = (mdir / "bin" / "kartframe").is_file() and bool(state)
        error = (mdir / "error").read_text().strip() if (mdir / "error").exists() else ""
        pack = packs.get(pack_id, {})
        ed = next((e for e in pack.get("editions", []) if e["id"] == state.get("edition")), None)
        update = bool(installed and ed and state.get("release") and ed.get("release")
                      and ed["install"].get("type") != "link" and ed["release"] != state["release"])
        out["packs"].append({
            "id": pack_id, "name": pack.get("name", state.get("name", pack_id)),
            "state": "working" if job else ("failed" if error else ("installed" if installed else "none")),
            "edition": state.get("edition"), "version": state.get("version"), "update": update,
            "progress": {"percent": int(prog[0]) if prog and prog[0].isdigit() else 0,
                         "stage": prog[1] if len(prog) > 1 else "",
                         "text": prog[2].strip() if len(prog) > 2 else ""},
            "error": error,
            "editions": [dict({k: e[k] for k in ("id", "name", "tooltip", "size", "format", "version")},
                              direct=e["install"].get("type") != "link") for e in pack.get("editions", [])],
            "direct": any(e["install"].get("type") != "link" for e in pack.get("editions", [])),
            "link": pack.get("link", ""),
            "link_label": pack.get("link_label", ""),
        })
    return out


def toml_str(value):
    return json.dumps("" if value is None else str(value), ensure_ascii=False)  # a JSON string is a TOML basic string


def write_status(data=None):
    """mods/status.toml, the Mods page's view (the game reads it when it changes): written at the start of
    each run of the app, when a job starts and when it ends. Progress lives in mods/<id>/progress."""
    data = data or status()
    lines = ["# Written by frame/mods/kartframe_mods.py; the game's Mods page reads it.",
             f"selected = {toml_str(data['selected'])}", ""]
    for p in data["packs"]:
        lines += ["[[pack]]"] + [f"{k} = {toml_str(p.get(k))}" for k in ("id", "name", "state", "edition", "version", "error", "link", "link_label")]
        lines += [f"update = {'true' if p.get('update') else 'false'}", ""]
        for e in p["editions"]:
            lines += ["[[pack.editions]]"] + [f"{k} = {toml_str(e.get(k))}" for k in ("id", "name", "tooltip", "format", "version")]
            lines += [f"size = {int(e['size'] or 0)}", f"direct = {'true' if e['direct'] else 'false'}", ""]
    MODS.mkdir(parents=True, exist_ok=True)
    write_atomic(MODS / "status.toml", "\n".join(lines))


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("catalog")
    sub.add_parser("status").add_argument("--write", action="store_true", help="also write mods/status.toml (one live catalogue fetch)")
    for name in ("install", "update"):
        p = sub.add_parser(name)
        p.add_argument("id")
        p.add_argument("--edition")
    p = sub.add_parser("add")
    p.add_argument("id")
    p.add_argument("file")
    p.add_argument("--edition")
    for name in ("remove", "select", "cancel"):
        sub.add_parser(name).add_argument("id")
    p = sub.add_parser("job")
    p.add_argument("action")
    p.add_argument("id")
    p.add_argument("--edition")
    p.add_argument("--file")
    a = ap.parse_args(argv)
    if getattr(a, "id", None) and a.id != "base" and not ID_RE.match(a.id):
        print("not a pack id", file=sys.stderr)
        return 2
    try:
        if a.cmd == "catalog":
            print(json.dumps(load_catalog(), indent=1))
        elif a.cmd == "status":
            if a.write:
                load_catalog()  # this run's one live fetch, cached for the status below
                os.environ["KARTFRAME_MODS_STATUS_LIVE"] = "1"
                write_status()
            else:
                print(json.dumps(status(), indent=1))
        elif a.cmd in ("install", "update"):
            start_job(a.cmd, a.id, ["--edition", a.edition] if a.edition else [])
        elif a.cmd == "add":
            src = Path(a.file).resolve()
            if not src.exists():
                raise ModError("That file does not exist.")
            start_job("add", a.id, ["--file", str(src)] + (["--edition", a.edition] if a.edition else []))
        elif a.cmd == "remove":
            if running_job(a.id):
                raise ModError("A job for this pack is running; cancel it first.")
            remove(a.id)
            write_status()
        elif a.cmd == "select":
            select(a.id)
            write_status()
        elif a.cmd == "cancel":
            job = running_job(a.id)
            if job:
                os.killpg(int(job["pid"]), signal.SIGTERM)
                for _ in range(50):
                    if not pid_alive(job["pid"]):
                        break
                    time.sleep(0.1)
                (MODS / a.id / "job.json").unlink(missing_ok=True)
                progress(a.id, 0, "cancelled", "Cancelled")
                shutil.rmtree(MODS / a.id / "sd.new", ignore_errors=True)
            write_status()
        elif a.cmd == "job":
            return run_job(a.action, a.id, a.edition, a.file)
    except ModError as e:
        print(str(e), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
