# KartFrame library art: credits

Shipped in this folder, and original to KartFrame: `logo.png` (KARTFRAME in dark chrome over a blue ring with
"Wii" in its glass), `icon-*.png` (the dock and library icon: the ring on a blue rounded square, KF in the
glass) and `set/` (a silver-white backdrop with a swoosh, used only for a slot whose SteamGridDB download
fails; the portrait and wide carry the logo). All of it is drawn in code by `tools/make_art.py`, which I run
on my desktop. The proportions follow the Mario Kart Wii title.

The lettering is set in two fonts from the Google Fonts repository, both under the SIL Open Font License 1.1:
[Saira](https://github.com/Omnibus-Type/Saira) by Omnibus-Type (KARTFRAME and KF) and
[Nunito](https://github.com/googlefonts/nunito) by Vernon Adams, Cyreal and Jacques Le Bailly ("Wii").
`make_art.py` fetches them at a pinned commit and checks them; they are only rendered into the PNGs and never
shipped.

Mario Kart Wii, its characters and Wii are Nintendo's. This is an unofficial fan project.

## SteamGridDB art (downloaded at install time, not redistributed)

`art.py` installs these Mario Kart Wii assets (SteamGridDB game id 36054). On the portrait and the wide,
`kartframe-mods art-title` (the kit's helper, `runtime/tools/mods/art_title.h`) covers the game's title and
puts our logo in its place at the same size, on the Frame at install. If the helper is missing or fails, the
image is installed as it is. The hero is used as it is, scaled from 3840x1240 to 1920x620:

| Slot | SGDB asset | Author | Notes |
|---|---|---|---|
| portrait 600x900 | grid 61323 | AVEX | key art: race scene, Mario Kart Wii title (replaced by our logo), no other text |
| wide 920x430 | grid 263653 | Sho. | title left (replaced by our logo), Luigi and Mario right, no other text |
| hero 1920x620 | hero 185189 (3840x1240) | MegaCrashFan96 | text-free; waifu2x upscale of hero 161458 (CaptainScarLeg) |

The logo slot is our logo (Steam draws it over the hero), the icon slot is ours.

Looked at and not used: portrait 200684 (Winchester7314), 66599, 858703 and 390641 (clean, but a
different scene than the hero), 692543 and 823102 (Nintendo, ESRB or Wii marks), 846471 and 860106
(a fan-project title); wide 840335, 268131, 578675 (marks or crops), 846472 and 860107 (a fan-project
title); hero 720 (LeMalgache, text-free), 7057, 162431 and 55735 (title or Wii mark),
101598 (blurred Luigi Circuit).

The CDN links are fixed in `art.py` and need no key. If a link dies, `art.py` looks the asset up again
with an API key from `$SGDB_API_KEY` or the file `api_key` in `~/.config/steamgriddb`; without a key, or
with `--sgdb no`, that slot gets the shipped backdrop.
