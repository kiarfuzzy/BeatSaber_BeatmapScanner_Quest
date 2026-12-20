# Beatmap Scanner (Quest)

Quest port of [Loloppe/BeatSaber_BeatmapScanner](https://github.com/Loloppe/BeatSaber_BeatmapScanner),
built for Beat Saber Quest **1.40.8 (1.40.8_7379)**.

![Beatmap Scanner panel in song select, showing Pass, Tech, SS, BL, Crouch, EBPM, NPS, NJS, Chains, Sliders, Parity and map version](preview.jpg)

## What it shows

A floating panel in song select with:

| Cell | Source |
| --- | --- |
| Pass rating | BeatLeader `/map/hash/{hash}` → `passRating` |
| Tech rating | BeatLeader → `techRating` |
| SS stars | ScoreSaber `leaderboard/by-hash/{hash}/info?difficulty=…` |
| BL stars | BeatLeader → `stars` (only when the difficulty is ranked) |
| Crouch walls | Computed locally from the map file (port of beatleader-analyzer `WallClassifier`) |
| EBPM | BeatLeader → `peakSustainedEBPM` |
| NPS | BeatLeader → `nps` |
| NJS | BeatLeader → `njs` |
| Chains | BeatLeader → `chains` (local chain count as fallback) |
| Sliders | Detected locally (groups of swept notes) |
| Parity errors | BeatSaver `paritySummary.errors` (KivalEvan MapCheck); local parity predictor as fallback |
| Map version | Full version (e.g. `V3.3.0`), from the difficulty file (BeatLeader as fallback); V2 white, V3 yellow, V4 magenta |
| BeatSaver rating | BeatSaver `/maps/hash/{hash}` → `stats.score`, shown as a percentage |
| Linearity | BeatLeader → `linearPercentage`, shown as `Linear` (0–1) |
| SPS | Computed locally like KivalEvan MapCheck: total swings ÷ interactive span |
| Swings | Computed locally like KivalEvan MapCheck: total swings across both hands |

Stars are rendered with a real `★` suffix (e.g. `BL  6.52★`). The panel uses the
game's `Teko-Medium SDF` font, the same one BeatLeader uses for stars. Values that are
unavailable show `--`.

Pass is white below 6, yellow from 6 to 9 and magenta above 9. Tech is white below
5, yellow from 5 to 8 and magenta above 8. Stars (SS and BL) are white below 5,
yellow from 5 up to 8, and magenta from 8 up. Crouch walls and parity errors are
white at 0, yellow from 1 to 9 and magenta from 10 up. NPS is white below 6,
yellow from 6 to 8 and magenta above 8. NJS is white below 18, yellow from 18 to
21 and magenta above 21. Chains and sliders are white below 50, yellow from 50 to
99 and magenta from 100 up. The BeatSaver rating is white below 85%, yellow from
85% to 90% and magenta above 90%. Linearity, SPS and swings are white for now.

### Sliders

A slider is a run of **two or more same-colour notes** that one saber swing can pass
through:

- consecutive notes are at most **0.26 beats** apart;
- each step is either geometrically aligned with the cut direction, both notes are
  dots, or the two cut directions are within 67.5° of each other;
- stacked notes on the same cell only slide when their direction matches exactly (or
  both are dots);
- a bomb between two notes breaks the sweep.

Each group counts as **one** slider (and one swing), not one per pair.

BeatLeader's API also has a field called `sliders`, but it counts **arcs**, not
note groups, so the panel ignores it and uses only the local detection above.

### SPS and swings

BeatLeader does not expose these values, so they are computed from the map file
with the same rules as [KivalEvan's MapCheck](https://github.com/KivalEvan/BeatSaber-MapCheck)
(the `bsmap` swing extension):

- each hand starts a new swing on its first note and whenever the next same-colour
  note is more than **70 ms** later, so multi-note sliders / doubles inside that
  window count as one swing;
- `Swings` is the total swing count across both hands;
- `SPS` is the `Calculated` value from MapCheck: total swings divided by the
  elapsed real time between the first and last interactive object (notes, bombs,
  chains and centre-lane walls), using the map's BPM events or the v4 `AudioData.dat`
  tempo timeline.

### Parity errors

BeatSaver computes parity with KivalEvan's MapCheck (the same analysis behind
[kivalevan.me/BeatSaber-MapCheck](https://kivalevan.me/BeatSaber-MapCheck/)) and exposes it
per difficulty as `paritySummary.errors` in
`https://api.beatsaver.com/maps/hash/{hash}`. The panel shows that number, so it matches
the parity errors listed on beatsaver.com.

If BeatSaver has no entry for the map (or the difficulty is not on BeatSaver), the panel
falls back to a local port of the BeatLeader analyzer's `ParityPredictor`:

- a dynamic-programming pass picks the cheapest forehand/backhand path through each
  hand's swings, using the analyzer's comfort, rotation, reset and backhand costs;
- a reset (same parity twice) is counted as an error;
- bombs between swings make a reset cheap, so those intervals are not errors;
- multi-note sliders count as a single swing, so their notes never turn into several
  false resets;
- the analyzer's flow/mixed/reset style costs are applied automatically.

The map file is authoritative for sliders; BeatSaver is authoritative for parity errors
when it has the map, and BeatLeader is used for pass/tech/stars/EBPM/NPS/NJS/chains.

The floating panel is recreated after a scene change and re-applies the game font each
time it is shown. The font is always paired with the font asset's own material, so the
glyphs are sampled from the same atlas TMP rebuilds; this avoids the scrambled text that
happens when a font and a material from different asset sets are mixed.

## Install

1. Copy `BeatmapScanner.qmod` to the headset.
2. Install it with QuestPatcher (Mods → drag & drop the file) or ModsBeforeFriday.
3. Dependencies declared in the qmod: beatsaber-hook, custom-types, bsml, paper2_scotland2,
   songcore.

## Usage

- The panel appears in song select, slightly above the song list, after picking a song.
- Moving is off by default. Enable **Enable panel move** in mod settings to show the
  white move pill under the panel; grab it to move the panel. The position is kept for
  the session.
- The panel cannot be pushed further away than its default position, so it always
  stays within pointer range and can be grabbed again. It can still be pulled closer
  and moved around.
- If it ends up somewhere unreachable: **Settings → Mod Settings → Beatmap Scanner →
  Reset panel position**.
- Every field can be toggled independently in the same settings menu. Disabled
  fields are removed from the grid and the remaining rows close the gap, so the
  panel stays compact instead of leaving blank slots. Rows are left-aligned so a
  value changing width does not make the layout jump between songs.

## Notes / limitations

- Pass/tech/BL stars/EBPM/NPS only exist for maps that are on BeatLeader; OST songs and
  unranked maps will show `--` for those.
- ScoreSaber stars are only queried for the Standard characteristic.
- Crouch walls require a local custom map (path from SongCore); OST maps won't show them.
- Local timing converts beats to seconds with the map's BPM events (or the v4
  `AudioData.dat` tempo timeline) and Info.dat BPM.
- SPS and swings require the local map file; OST maps show `--` for them.

## Security

All HTTPS requests verify the server certificate and hostname against the Android
system trust store (`/apex/com.android.conscrypt/cacerts`, falling back to
`/system/etc/security/cacerts`). The mod only reads public BeatLeader, ScoreSaber
and BeatSaver data and sends no credentials.

## Build

Fresh clone: install QPM and the Android NDK, then write the NDK path into
`ndkpath.txt` (one line, e.g. `C:\path\to\ndk`). From this directory:

```powershell
qpm restore
cmake -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -B build
cmake --build build
qpm qmod manifest
powershell -File .\buildQMOD.ps1 BeatmapScanner
```

Output: `BeatmapScanner.qmod`.

## License

MIT. This port keeps the license and copyright notice of the original
[BeatSaber_BeatmapScanner](https://github.com/Loloppe/BeatSaber_BeatmapScanner);
see `LICENSE.txt`.
