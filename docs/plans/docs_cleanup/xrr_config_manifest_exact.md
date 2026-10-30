# Ledger: docs/designs/architecture/xrr_config_manifest_exact.md

Package S, target `docs/guides/session_lifecycle.md`, section "Connect: the HELLO checks". `HS` =
`src/xrGame/xrRazom/net/xrr_net_handshake.cpp`; `INI` = `src/xrCore/Xr_ini.cpp`.

## 1. Verdict

**FOLD → `guides/session_lifecycle.md` (Connect: the HELLO checks).** Built and committed (9c5fdf4fe,
"The config-mismatch diff hashes each file's bytes, not its DLTX winners"); the doc's "implemented
(uncommitted)" and "proto left at 103" are stale (proto is 145). The guide already carries most of the
mechanism; the fold is small: a few missing details, the decisions, and a home for "Not covered".

## 2. Facts to fold

### The record at the loader
- `CInifile::record_loaded_file(full_path, IReader*)` (`INI`, `record_loaded_file`) hashes the opened
  bytes before the parse consumes the stream: crc32 over the bytes with every `0x0D` skipped; size raw.
  Called from `CInifile::Load` (root, only when `m_file_name` is set) and `CInifile::loadFile` (every
  `#include` and DLTX `mod_*` file). **[in-guide: Connect]** (guide names `record_loaded_file` and the
  `0x0D` rule).
- Key = full path with the root file's directory prefix stripped (same `_splitpath` of `m_file_name`
  the loader builds every path from), lowercased; basename fallback when the prefix does not match
  (reader-constructed instances). Stored in `CInifile::m_loaded_files`
  (`xr_map<xr_string, LoadedFile{crc,size,path}>`, `src/xrCore/Xr_ini.h`, accessor `loaded_files()`).
  **[in-guide: Connect]** ("config-relative lowercase path").
- The record runs unguarded by any bridge predicate: `pSettings` loads in `x_ray.cpp` (engine init,
  `xr_new<CInifile>(fname, TRUE)`), before any session; it is a read-only side record. **[missing]**
  (one line, useful as the reason an `xrCore` edit has no `xrr_*` guard).
- A cache-served `CInifile` (DLTX `CachedData`, `CInifile` ctor) returns before `Load`, so it has an
  empty file map. `pSettings` is the first loader of `system.ltx`, and `reload_system_ini`
  (`src/xrServerEntities/script_ini_file_script.cpp`) calls `InvalidateCache()` first, so `pSettings`
  always has a full map. **[missing]** (optional; a trap for anyone reusing `loaded_files()` on other
  instances).

### The manifest and the diff (`HS`)
- `xrr_local_config_manifest`: `pSettings->loaded_files()` in map (key) order, minus
  `localization.ltx`; computed once (function-static). **[in-guide: Connect]**.
- Wire: `u32 count`, then per entry `str name` + `u32 crc` (`xrr_write_config_manifest`). Reader
  `xrr_read_config_manifest` rejects `count > 65535`, reserves only what the remaining bytes can encode
  (pre-auth input), and re-sorts by name because wire order is untrusted. **[missing]** (one line: the
  reader treats the manifest as untrusted).
- `xrr_cfg_file_where`: size and loaded path from the local record; archive from `FS.exist` on the
  **lowercased** path (`exist()` does not fold case like `r_open()`, so unfolded an archived file reads
  as loose), appended as ` [<db path>]` when `vfs != u32(-1)`. **[in-guide: Connect]** for the archive;
  the lowercase trap is **[missing]**.
- `xrr_log_config_manifest_diff`: merge-walk of both sorted lists; three line kinds `DIFFERS` (both
  crcs, local size + path + archive), `ONLY HERE` (local crc, size, path, archive), `NOT HERE` (remote
  crc only). Capped at 60 lines (`MAX_LINES`) with an "... and N more" line; a summary line
  `cfg-diff vs <side>: N differ, N missing here, N extra here (N files here, N on the <side>)`.
  **[guide-wrong: Connect]**, minor: the guide says "When a side prints a diff line, it adds its own
  size, loaded path and the archive". A `NOT HERE` line carries none of them (the file is not local).
  The cap and the summary line are **[missing]**.
- If the fingerprints differ but no entry differs, the differ logs "fingerprints differ but every
  loaded config file is byte-identical … please report this". **[missing]**; see §8(b): this is not
  "should not happen" when only an `xrr_rewrites` file differs.
- The host runs the diff and sends `HELLO_MODS_DIFF` (`u8 waived` + its manifest) both when it rejects
  and when `xrr_skip_mod_check` waives; only the reject closes, and only that close lingers
  (`CloseConnection(..., true)`). The peer's `xrr_on_mods_diff_received` logs "host rejected the join"
  or "host WAIVED the mod check … UNSUPPORTED session" and the same diff. **[in-guide: Connect]**
  (waiver, linger, peer diff); that the waived case still sends the diff is **[missing]** (the guide
  only implies it with "logs the session as unsupported").
- Startup identity lines from `xrr_handshake_log_identity` (called by `xrr_net_global_init`,
  `net/xrr_net_init.cpp`): `mod vX, protocol N`, `config fingerprint: %08x (N files in manifest)`,
  `message table fingerprint`, then the task-ltx crc and spawn fingerprint lines. **[missing]** (log
  table: the file count line is how G1 compares installs).

### The HELLO itself (checked while here; anchors for the guide's table)
- Sent by the link's poll thread (`XrrLink::poll_loop`, `net/xrr_link.cpp`) when a pending connection
  appears; field order (`xrr_send_hello`): proto `u8`, mod version str, `u32` caps (reserved, 0), `u64`
  snetid, nickname str, cfg fp, msg-table fp, task-ltx crc, spawn fp, manifest. **[in-guide: Connect]**
  (set of fields; the guide does not claim an order; the reserved caps word is unmentioned, fine).
- Check order in `xrr_on_hello_received` = guide table order (proto, table, config, task ltx, world,
  own LAN id, already known, cap, nickname). **[in-guide: Connect]**.
- Nickname check is case-insensitive (`_stricmp`) against every connected peer and the host's
  `get_nickname()`. **[missing]** (one word in the table: "not taken (case-insensitive)").
- Every reject except the already-known case also queues a host-side `queue_join_notice(nick,
  "reject", <reason>)`, delivered to Lua `OnJoinNotice` (`xrr_net_server.script`) once the host's level
  is live. **[missing]** (may belong to the join-notify ledger instead; mention once).
- On accept: `players.add_peer`, then `peer_db().ensure(nick, peer_id)` (PeerDb record keyed by
  nickname is created at HELLO), the accept log, `XrrMcmSync::send_snapshot`, `OnPlayerConnected`.
  **[missing]** (`ensure` at HELLO; the guide's step 3 skips it).
- `xrr_max_players` is registered 1..4 (`console_commands.cpp`, `CMD4(CCC_Integer, "xrr_max_players",
  …, 1, 4)`); the check is `cap > 0 && peers >= cap`. **[missing]** (range only).

### Engine fact found on the way (not session-specific)
- `CInifile::loadFile` (`INI`) `strcpy`s the include's name into the caller's `currentFileName` and
  never restores it, so keys parsed after an `#include` line are attributed to the included file
  (`Item::filename`, DLTX `SectionToFilename` / `OverrideToFilename`). Vanilla/upstream DLTX; both
  machines misattribute identically. Verified: `loadFile` body, no restore after `LTXLoad`. Home: an
  engine doc (`docs/engine/ui-dxml-fonts.md` "dxml and XML loading" is the nearest; the governing
  session picks), not the session guide.

## 3. Decisions worth keeping

None of these is in the guide yet.
- **Hash the bytes each file had when the loader opened it, not the DLTX winners.** The old manifest
  bucketed merged items by `Item::filename` (the file that won each key), so a file's CRC was the
  residue it still owned; `DIFFERS` could name an identical bystander, `!key` deletes and zero-winner
  files were invisible, and no number was checkable. Byte CRCs cover deletes, includes, empty sections.
- **Raw bytes over a CRC of the parsed items** (the issue's proposal): two insertion points that
  already hold the reader and path, no parser state, immune to the `currentFileName` misattribution,
  and the number matches what 7-Zip shows.
- **Replace the winner CRC, don't ship both:** with exact CRCs a residue shift is always explained by a
  listed file.
- **Accepted cost: a comment/whitespace-only edit reads as `DIFFERS`**, but only beside a real
  difference (the diff prints only when the merged fingerprint already differs). Line endings, the one
  class that can hit every file at once (Linux flattened peer, autocrlf), are excluded from the hash.
- **No remote size or path on the wire:** the other side's log carries its own on the same line.

## 4. Open items / known gaps ("#not-covered" and the gates)

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| Differences outside `pSettings` (task ltx, all.spawn and its overlays) keep their own fingerprint and reason; neither names a file | yes: task-ltx and world rejects log two crcs only (`xrr_on_hello_received`) | — | guide known gaps (one line: "a task-ltx or world mismatch names no file") |
| `xrr_rewrites\*.ltx` are folded into the config fingerprint (`xrr_rewrite_files_fingerprint`) but are not in the manifest: a rewrite-only difference rejects with the "every file byte-identical … please report" line | yes (new, §8b) | — | guide known gaps + `code_issues_to_revalidate.md` |
| Comment/whitespace-only difference prints `DIFFERS` beside a real one | yes, by design | — | guide decisions (accepted), not a gap |
| G1 (identical installs, no cfg-diff, file counts match) unrun | — | unrun | ask user; guide test note if still unrun |
| G4 (comment-only difference joins, nothing logged) unrun | — | unrun | ask user; follows statically from the fingerprint being over merged items, so low risk |

The guide's Known-gaps line says the "#not-covered" section holds "comment-only differences, the
unrun gates". The section holds the outside-`pSettings` item and the comment-only item; the unrun
gates are in the doc's status line. After the fold, the guide's known-gaps bullet should carry the
items above itself instead of linking.

## 5. Contradictions (prefix CS)

- **CS1 status.** Doc: "implemented (uncommitted) … Proto left at 103". Tree: committed 9c5fdf4fe;
  `XRR_PROTOCOL_VERSION = 145` (`HS`). Doc stale, code right.
- **CS2 guide diff-line wording** (guide vs code): guide "When a side prints a diff line, it adds its
  own size, loaded path and the archive"; code: `NOT HERE` lines print only the remote crc
  (`xrr_log_config_manifest_diff`). Guide imprecise; fix in the fold.
- **CS3 the "should not happen" fallback.** Doc §Changes and the code's log text: total 0 with differing
  fingerprints "should not happen". Code: `xrr_local_config_fingerprint` also folds in
  `xrr_rewrite_files_fingerprint`, whose files are separate `CInifile` instances
  (`core/xrr_script_rewrite.cpp`) and not in `pSettings`' manifest, so it happens whenever only a
  rewrite file differs. The design predates the rewrite fold-in; code message is wrong for that case.

## 6. In-game test status (verbatim-ish)

- Status line: "GAMMA-verified 2026-09-13, host + 1 peer, one combined run: G2, G3, G5, G6, G7 and the
  line-ending exclusion pass; G1 and G4 unrun."
- §Test gates: G1–G7 listed as gates (no per-gate result beyond the status line).
- Questions for the user: were G1 and G4 ever run since? Has the diff been seen in a real reject since
  (forwarded tester logs would show `cfg-diff:` lines with paths and archives)?

## 7. Drop list

- Status block, issue #40 link, proto 103 decision (§Protocol).
- §Symptom narrative (the AK-105 kits bystander) beyond one sentence in the decision.
- §Root cause line numbers (`:106`, `:330`, `:1300`, `:866`, `:192`, `x_ray.cpp:210`) and the
  "measured file loses 28 % of its keys" figure.
- §Changes (a change list for a built feature), the issue's part (a) discussion, and the
  "no Lua, no locale strings" note.
- Test-gate procedure text (the hardlink caveat for one-sided fixtures on a GAMMA pair is a testing
  tip; keep only if the guide has a testing section, otherwise drop).

## 8. Code findings

(a) Wrong code comments:
- `HS`, `xrr_log_config_manifest_diff`, the total-0 message: "the merged config differs while no file
  does, which should not happen; please report this". Wrong when the difference is in an
  `xrr_rewrites` file (CS3). It is a log string, not a comment; listed here for the fix pass.

(b) Suspected defects:
- **Rewrite files absent from the manifest** (`HS` `xrr_local_config_manifest` vs
  `xrr_local_config_fingerprint` → `xrr_rewrite_files_fingerprint`, `core/xrr_script_rewrite.cpp`). A
  peer whose only difference is an `xrr_rewrites\*.ltx` is rejected with no file named and a "please
  report" line. Sure about the mechanism (read both functions); not seen in a log. Also: those files are
  hashed with CR bytes included, unlike the manifest, so a line-ending-normalised peer would be
  rejected on them (same certainty, not observed).
- Low: the fingerprint and manifest are cached function-statics, while `xrr_cfg_file_where` reads
  `pSettings->loaded_files()` live; after a script `reload_system_ini()` with changed files the diff
  would pair the init-time crc with the new size/path. Edge case only; not worth a fix unless a mod
  reloads the system ini with different content.

## 9. Stale claims in other docs

- `docs/README.md` row: "implemented" — fine; it will go with the source.
- The guide links this design twice: "Design: [xrr_config_manifest_exact.md]" at the end of the
  config-mismatch paragraphs (Connect) and the Known-gaps `#not-covered` bullet. Phase 3 repoints both.
- None other seen.
