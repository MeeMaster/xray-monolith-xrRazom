# Config-mismatch diff: exact per-file CRCs (issue #40)

Status: design v1 reviewed and **implemented** (uncommitted). GAMMA-verified
2026-09-13, host + 1 peer, one combined run: G2, G3, G5, G6, G7 and the
line-ending exclusion pass; G1 and G4 unrun. Proto left at 103 on the assumption it
is unpublished. Issue:
https://github.com/Riabkov/xray-monolith-xrRazom/issues/40

## Symptom

A GAMMA join (Windows host, Linux peer on a flattened install) was rejected
with a one-line diff:

```
![xrRazom] cfg-diff: DIFFERS   mod_system_zz_3dss_ak105_kits.ltx
![xrRazom] cfg-diff vs host: 1 differ, 0 missing here, 0 extra here (1196 files here, 1196 on the host)
```

Both players hashed that file, got the same sha1, and concluded the diff was
wrong. It was not: the file was a bystander. Nothing in the log let them see
that, and one of them was hashing an MO2 folder copy the engine never loads.

## Root cause

`xrr_local_config_manifest()` (`src/xrGame/xrRazom/net/xrr_net_handshake.cpp:106`)
walks the *merged* `pSettings` and buckets each surviving item by
`CInifile::Item::filename` — the lowercase basename of the file that *won* the
DLTX merge for that key. A file's manifest CRC is therefore the residue it still
owns after every later file overrode it, not its content. `DIFFERS` then means
either "this file's content differs" or "this file is identical and some other
file changed which keys it wins". The measured file loses 28% of its keys to
five later-loading files, two of them optional add-ons; it is pure residue.

Three further blind spots follow from hashing winners:

- a DLTX `!key` delete removes the key from the merge, so no file's CRC
  reflects it; a delete applied on one side only shifts another file's residue
  with no missing/extra line;
- a file that wins zero keys has no manifest entry at all, so it is invisible
  to the diff on both sides;
- the manifest prints a bare basename with no path and no number a player can
  check against the other machine.

A fourth, unrelated to this issue but worth knowing before building on
`Item::filename`: `CInifile::loadFile` (`src/xrCore/Xr_ini.cpp:330`) `strcpy`s
the include's name into the caller's shared `currentFileName` buffer and never
restores it, so keys parsed *after* an `#include` line are attributed to the
included file. Both machines misattribute identically, so today's diff still
holds, but any per-item accumulation keyed on `currentFileName` inherits it.

## Design

**Hash the bytes of every file the loader opens, at the loader.** Both
`CInifile::Load` (the root, `Xr_ini.cpp:1300`) and `CInifile::loadFile` (every
`#include` and every DLTX `mod_*` file, `Xr_ini.cpp:330`) hold the freshly
opened `IReader` and the full path. Record, per `CInifile` instance:

```
key   = path relative to the root file's directory, lowercased
value = { crc32 of the bytes with 0x0D dropped, byte length, full path as opened }
```

The key prefix matches by construction: every path the loader opens is built
by `strconcat` from the directory `_splitpath` extracts from `m_file_name`,
so stripping a prefix obtained by the same `_splitpath` cannot fail on one
machine and succeed on the other. The basename fallback exists only for
reader-constructed instances that have no file name; it is not a hardening
point.

CR bytes are dropped from the hash (size stays raw) because line-ending
normalisation is the one cosmetic difference that plausibly hits an entire
install at once — a Linux peer on a flattened tree, a git checkout with
autocrlf — and would bury the real line under the 60-line cap. The player
never computes this number by hand: both sides' values are on the log line.

The recording runs unguarded by any bridge predicate, on purpose: `pSettings`
loads in `x_ray.cpp` at engine init, before xrGame exists and before any
session, so no predicate could be true yet; the record has no behavioural
effect on any code path.

The manifest becomes that map of `pSettings`, minus `localization.ltx` (it
carries the per-install language, the same reason `[string_table]` is skipped
by the fingerprint). Wire shape is unchanged: `u32 count`, then
`str name + u32 crc` per entry; only the key text and the meaning of the CRC
change.

The diff logger prints, per line, everything a player needs to act:

```
![xrRazom] cfg-diff: DIFFERS   mod_system_zz_foo.ltx  here 1a2b3c4d 12345 B, host 5e6f7a8b — D:\Games\Anomaly\gamedata\configs\mod_system_zz_foo.ltx
![xrRazom] cfg-diff: ONLY HERE weapons\w_ak105.ltx  here 9f0e1d2c 4321 B (the host doesn't have it) — D:\Games\Anomaly\gamedata\configs\weapons\w_ak105.ltx [db\configs\configs.db0]
![xrRazom] cfg-diff: NOT HERE  mod_system_zz_bar.ltx  host 33445566 (the host has it, this install doesn't)
```

One line per file, prefixed, so the log tooling that anchors on
`![xrRazom]` keeps the path. Path comes straight from the recorded full path —
it is the file the engine actually loaded, which is the whole point. When
`FS.exist(path)` reports `vfs != u32(-1)` the line appends the archive
(`FS.m_archives[vfs].path` in brackets), so a base-game file is not mistaken
for a loose one. Remote size is not shipped: the other player's log carries
their own size on the same line.

### Why raw bytes, not parsed items

The issue proposes accumulating a CRC over parsed `(section, key, value)` at
the item-insert chokepoint (`Xr_ini.cpp:866`). Raw bytes are simpler and
strictly more useful here:

- two insertion points that already have the reader and the path, no parser
  state, no section-header special case for item-less sections, no exposure to
  the `currentFileName` misattribution above;
- the number is one a player can verify: 7-Zip shows CRC32 per file, and
  Explorer shows the size;
- everything that can change the merge is covered: deletes, zero-winner files,
  empty sections, includes.

The cost is that a cosmetic difference (comment, whitespace) also reads as
`DIFFERS`. That line is only ever printed when the merged fingerprint already
differs, so cosmetic noise can only appear *next to* a real difference, never
cause a rejection on its own; and the one cosmetic class that could hit every
file at once, line endings, is excluded from the hash. Accepted.

### Why replace the winner CRC rather than ship both

With exact content CRCs, a residue shift is always caused by a content
difference or a missing/extra file that is itself on the list. A "lost keys to
another file" line would never carry information the list doesn't already
hold. One CRC, one meaning.

### Cost and vanilla behaviour

`crc32` over every file `CInifile` opens: the `system.ltx` tree is a few MB,
well under 10 ms once at engine init; script `ini_file` objects are tiny. One
map entry per loaded file (~1200 for GAMMA's `pSettings`). No behaviour
changes; this is a read-only side record. The DLTX parse cache
(`CachedData`, `Xr_ini.cpp:192`) stores sections only, so a cache-served
instance has an empty file map — `pSettings` is the first loader of
`system.ltx` (`x_ray.cpp:210`) and populates the cache, so it never is.

### Protocol

`XRR_PROTOCOL_VERSION` is 103 (`xrr_net_handshake.cpp:19`). The manifest's
payload keeps its shape but changes meaning, which is a bump by the standing
rule — *if 103 has been published to testers*. If 103 is still unpublished the
change rides on it. Decide at implementation time.

## Changes

1. `src/xrCore/Xr_ini.h` — a `LoadedFile { u32 crc; u32 size; shared_str path; }`
   and a `xr_map<xr_string, LoadedFile>` member plus a const accessor.
   Comment: what the key is, that same-name collisions cannot happen (keys are
   relative paths), and that the map records bytes as opened, before parsing.
2. `src/xrCore/Xr_ini.cpp` — one recording call in `Load` and one in
   `loadFile`, hashing `pointer()` for `elapsed()` bytes with `0x0D` skipped.
   Key derivation: strip the root file's directory prefix from the full path
   when it matches, else basename; lowercase. Mark both edits as xrRazom.
3. `src/xrGame/xrRazom/net/xrr_net_handshake.cpp` —
   - `xrr_local_config_manifest()` reads `pSettings`' file map, skips
     `localization.ltx`, sorts by key; the winner-bucketing walk and its
     "reading a diff, by construction" comment block go;
   - `xrr_log_config_manifest_diff` prints crc + size + path (+ archive) per
     line as above; the "no per-file difference found" fallback stays but is
     reworded — it now means the merge differs while every loaded file is
     byte-identical, which should not happen and is worth a report;
   - startup line `config fingerprint: … (N files in manifest)` unchanged.
   - `XRR_PROTOCOL_VERSION` per the decision above.
4. No Lua, no locale strings, no doc text: `ui_xrr_mods_mismatch` and the
   ModDB pages only say "look for cfg-diff in the log", which stays true.

The issue's part (a) — a separate no-proto-change step logging path + byte CRC
from a `FS.r_open` lookup — is folded in rather than done first: its CRC *is*
this manifest's CRC, and its path lookup by basename cannot resolve include
files in subdirectories, so shipping it alone would be replaced wholesale a
step later.

## Test gates (host + 1 peer, base Anomaly installs from `build.local.ps1`)

On a GAMMA pair the flattened peer's files are hardlinks into the GAMMA mods folder, so a one-sided
fixture must delete the file and write a new one; an edit in place changes both installs.

- **G1** identical installs: join succeeds, no cfg-diff lines, startup file
  count matches on both logs.
- **G2** peer has an extra `mod_system_zz_test.ltx` with one override key:
  reject; peer log shows `ONLY HERE` with crc, size and the loose path; host
  log shows `NOT HERE` with the peer's crc. No `DIFFERS` line for the base
  file it overrides (that was the old residue artefact).
- **G3** both have the file, peer's differs by one key value: `DIFFERS` with
  both CRCs, matching size difference, path on both sides.
- **G4** both have the file, peer's differs by a comment only: fingerprints
  equal, join succeeds, nothing logged.
- **G5** host English, peer Russian: join succeeds (localization.ltx skipped).
- **G6** `xrr_skip_mod_check` on with G3's setup: both logs still brand the
  session unsupported and carry the same enriched lines.
- **G7** archive naming: one side drops a loose, edited copy of an archived
  file's relative path (say `weapons\w_ak74.ltx`) into
  `gamedata\configs\weapons\`; loose beats db, so that side reads the loose
  file and the other reads the archive. The `DIFFERS` line shows a loose path
  on one side and the archive in brackets on the other.

## Not covered

- Differences outside `pSettings` (task manager ltx, all.spawn) keep their own
  fingerprints and rejection reasons; unchanged.
- A comment- or whitespace-only difference in a file next to a real one prints
  as `DIFFERS`; see trade-off above. Line endings are already excluded.
