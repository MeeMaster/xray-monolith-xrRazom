# Script fingerprint in the handshake

Status: design, not implemented.

## 1. The gap

`xrr_net_handshake.cpp` currently gates a join on four things:

| Field | Covers |
| --- | --- |
| `XRR_PROTOCOL_VERSION` (u8) | the C++ wire format |
| `cfg_hash` (u32) + per-file manifest | merged `pSettings` (`configs/**/*.ltx`), minus `[string_table]` |
| `task_ltx_crc` (u32) | `task_manager.ltx` + `tm_*` / `mod_task_manager_*` overlays (not in `pSettings`) |
| `spawn_hash` (u32) | `all.spawn` header (version + GUIDs + counts) |

Nothing covers **what the Lua VM loads**. That is a real hole, not a theoretical one:

- **xrRazom's own ~70 deployed scripts.** `xrr_net_client.script` / `xrr_net_server.script` are the
  two halves of the RPC surface; every `xrr_patch_*.script` is load-bearing sync logic. A stale
  `build.ps1 -SkipBuild` on one install passes the handshake today and produces exactly the failure
  CLAUDE.md already warns about for exes — a log that looks valid and answers a different question.
  `XRR_PROTOCOL_VERSION` only proves the *binaries* match.
- **Script-only mods and script-only mod updates.** GAMMA ships plenty of pure-script patches, and a
  great many mod updates touch only `.script` files. Those slip past `cfg_hash` entirely.
- **Hand edits.** The single most likely divergence during testing.

## 2. Feasibility: yes, and the mechanism already exists

**Enumeration.** `FS.file_list(set, "$game_scripts$", FS_ListFiles, "*.script,*.lua")` returns the
**override-resolved merged set**: `CLocatorAPI::Register` (LocatorAPI.cpp:224) puts archive entries
and loose files into one lowercased namespace and lets a later registration overwrite an earlier one
— that *is* the mechanism by which loose `gamedata\` wins over `db/*.db0`, so the listing is by
construction "what the game will actually load". `file_list` yields names **relative** to the path
root, so the manifest is install-root- and MO2-independent, and `m_files` is a sorted set, so
iteration order matches across machines for free. Proven in production by
`get_files_list(tips, "$game_scripts$", ".script")` (console_commands.cpp:1829), which works in
vanilla installs where every script is archived.

**Hashing.** `IReader* r = FS.r_open("$game_scripts$", rel); crc32(r->pointer(), r->length())` — the
exact idiom `CLocatorAPI::auth_runtime` (LocatorAPI_auth.cpp:95) already uses. Do **not** use
`CLocatorAPI::file::crc`: it is populated only for archived entries (0 for loose ones), so a file
that is archived on one install and loose on the other would compare unequal for no reason.

**Cost.** Measured against a full GAMMA merge (`D:\Games\Anomaly GAMMA Peer\gamedata\scripts`):
1070 `.script` + 33 `.lua` = 1103 files, 13 MB. Reading all of them takes ~200 ms warm; crc32 over
13 MB is ~35 ms. One time, cached for process lifetime like the config fingerprint.

**Wire cost.** 1103 entries x (u16 len + name + u32 crc) ~= 36 KB, on top of the ~89 KB config
manifest already in HELLO. That is the wrong direction — see §4.2, which takes the manifest out of
HELLO entirely and makes the added domain free on the wire.

## 3. Constraints found during investigation

**The warm point is forced.** `xrr_send_hello` runs on the **GNS poll thread**
(`XrrNetManager::poll_loop`, xrr_net_manager.cpp:219). FS is not safe to touch there. The fingerprint
and the manifest must therefore be fully built on the main thread in `xrr_handshake_log_identity()`
(called from `xrr_net_global_init`, xrr_net_init.cpp:13) — exactly where and why
`XrrPstorEssentials::sections_crc()` is warmed. Not lazily on first HELLO. The consequence is that
the ~250 ms is paid on every launch, single-player included.

**The extension mask is not cosmetic.** It must be exactly what the VM loads and nothing else:

- `*.script` — `CScriptEngine::process_file` (script_engine.cpp:492)
- `*.lua` — `LoadKernelScriptToGlobal` (script_storage.cpp:349); `global.lua`,
  `dynamic_callbacks.lua`, and the whole `illish/lib/*.lua` set are real, loaded files.

Everything else must be excluded, because the GAMMA scripts tree currently carries inert junk that
would false-flag on cosmetic differences: 3 `.bak`, 1 `.script1`, 1 `.py`, 3 `.txt`, 2 `.json`, a
`.DS_Store`, and a `.vscode/` folder.

**Nothing writes into `gamedata/scripts` at runtime.** Checked: MCM and the options system write
under `$app_data_root$`. So there is no per-install churn to skip — no `[string_table]` equivalent.

**Case is safe.** `Register` lowercases every name, so on-disk case cannot diverge the hash.

**Line endings are the one real false-positive risk.** A content CRC is byte-exact, so a checkout
with a different `core.autocrlf` produces a *false* rejection. Today both installs are fed by the
same `build.ps1` copy (`-Remote` copies over SMB from the same working tree) and the GAMMA peer
flatten is hardlinked, so bytes are identical — but this repo already has CRLF artifacts on record.
See §5.

## 4. Design

Deliberately additive; no new message type, no new locale key.

**4.1 Fingerprint.** `xrr_local_scripts_fingerprint()` in `xrr_net_handshake.cpp`, cached exactly
like `xrr_local_config_fingerprint()`: walk the sorted `FS_FileSet`, and for each entry fold the
relative name and then the file content into one running crc32. Folding the *name* as well as the
content is what makes an added/removed file detectable, not just an edited one.

**4.2 Manifest — out of HELLO.** The manifest is **diagnostic data, not gating data**: the gate is
the u32 fingerprints, and the host handler reads `peer_manifest` for exactly one purpose, the call
to `xrr_log_config_manifest_diff` (xrr_net_handshake.cpp:403, :421 — nothing else touches it). So
~89 KB rides the first message of every *successful* join to serve a path that only runs on failure.
Adding scripts to it would make that ~125 KB.

Take it out. HELLO carries fingerprints only (~120 bytes). On mismatch the host closes as it does
today and sends `HELLO_MODS_DIFF` with **its** manifest; the peer diffs and logs. That receive path
already exists and already does exactly this (`xrr_on_mods_diff_received`) — the only thing lost is
the host's own copy of the diff, which is the same information mirrored, phrased from the other
side. See §5.3 for how to get it back if that matters.

The manifest builder itself is unchanged in shape and stays domain-agnostic: the struct
(`{xr_string name; u32 crc;}`), the writer, the reader and `xrr_log_config_manifest_diff` take a
sorted `(name, crc)` list and merge-diff it. It now carries both producers:

- config entries keep their bare DLTX basenames (`system.ltx`)
- script entries carry their `$game_scripts$`-relative path prefixed with `scripts\`
  (`scripts\xrr_net_client.script`, `scripts\illish\lib\mcm.lua`)
- concatenate and `std::sort` once by name — the two namespaces cannot collide, and the remote side
  already sorts whatever it receives (the wire order is untrusted)

Rename `xrr_local_config_manifest` -> `xrr_local_content_manifest` and the log prefix `cfg-diff` ->
`mod-diff`; `cfg-diff` appears in exactly one source file and nothing else greps for it.

**4.3 HELLO layout.** One new `u32`, and the manifest gone:

```
u8   proto_ver
str  mod_version
u32  caps
u64  snetid
str  nickname
u32  cfg_hash
u32  task_ltx_crc
u32  spawn_hash
u32  scripts_hash        <-- new
                         <-- manifest removed (~89 KB -> 0)
```

Bump `XRR_PROTOCOL_VERSION` (read the current value at the source).

`HELLO_MODS_DIFF` (0xAB) keeps its shape. Give it a leading `u8` domain byte so the peer's log names
which fingerprint diverged — that is the sub-action-byte extension the protocol rules prefer over a
second message type.

**4.4 Rejection.** Same class as a config mismatch, so it reuses `ui_xrr_mods_mismatch` rather than
minting a key — the existing English text is already domain-neutral ("Your mods don't match the
host's. Check the log ... for the list of differing files."). Keep `scripts_hash` as its own field
rather than folding it into `cfg_hash` so the host's log names the domain, and so a per-domain
policy stays possible later.

**4.5 Fail-open.** If `$game_scripts$` yields zero entries the fingerprint is 0. Keep the pstor
convention (0 matches 0) rather than the spawn convention (0 disables the check) — a zero-script
install cannot boot, so a 0 here means something is badly wrong on both sides or neither.

## 5. Decisions needed

1. **Line-ending policy.** (a) hash raw bytes and let `.gitattributes` own the problem
   (`* -text` / `eol=lf` over `xrRazom/gamedata/scripts`); or (b) hash CR-stripped bytes — feed
   crc32 the runs between `\r` using its `starting_crc` overload, ~10 lines, no copy, and it kills
   the class permanently including third-party mods unzipped by a tool that rewrote line endings.
   Recommendation: **(b)**. A CRLF-only difference is semantically identical to Lua, so normalising
   is not weakening the check — and a false rejection blocks a join outright.
2. **Hard reject vs warn-first.** The config check has a skip list proven by real testing; the script
   check has none yet. Recommendation: **hard reject from the start** — a silent script skew is
   precisely the failure that eats days, and the peer gets a per-file diff in its log, so it is
   self-diagnosing. Warn-first is the conservative alternative if the first GAMMA run surprises us.
3. **Host-side diff: drop it, or buy it back?** §4.2 drops it. Two ways to recover it, neither
   recommended for the first cut:
   - *Echo.* On mismatch the host sends its manifest and holds the connection one beat; the peer
     diffs and sends back only the **result** (a handful of names in the normal case), which the
     host logs before closing. One new message, one extra RTT, failure path only — and the host
     gets a better artifact than a manifest.
   - *Challenge.* Host sends its fingerprints on accept; the peer attaches its manifest to HELLO
     only when one differs. Keeps both diffs at today's failure-path cost — but puts an extra RTT
     on the **success** path to serve the failure path. Wrong trade.
4. **Scope: the whole `$game_scripts$` set, or `xrr_*` only?** Decide before implementing. The
   release ships two bundles from one checkout (`release.ps1 -Bundle Slim|Full`), and only Full
   carries FDDA (10 scripts), MCM (5) and UA (2). A hash over the whole merged set therefore makes
   Slim and Full players hard-reject each other. Scoping it to `xrr_*` scripts still catches a stale
   xrRazom deploy, which is this design's motivation. The two bundles pass today's config check
   because only xrMPE's `mod_system_*.ltx` reaches the merged `pSettings`, and xrMPE ships in both;
   FDDA and MCM read their own `.ltx` through a separate `ini_file()`, and UA is XML only.

## 6. Not worth doing: compressing the manifest

Measured on the GAMMA merge, for the record, so this stays settled: the 3920-entry name list is
114 KB raw, 23 KB gzipped; prefix-delta coding the sorted names and keeping the u32 crcs lands at
~77 KB (-40%). With the incompressible crcs a compressed full manifest is ~40 KB. Against ~120 bytes
for a fingerprints-only HELLO, none of that is worth the code. `rtc_compress` (rt_compressor.h) is
there if a future `HELLO_MODS_DIFF` ever needs it.

## 7. The adjacent, bigger gap — now cheap

With §4.2 done, adding a third domain costs nothing on the success path, so the next one is worth
taking: `$game_config$` `*.xml` **minus the `text\` subtree** (language-varying, for the same reason
`[string_table]` is skipped from `cfg_hash`). That is `gameplay/` — character profiles and dialogs —
and `ui/`: 345 files / 4.2 MB in the GAMMA mod merge alone, more once the base game's archived XML is
counted. None of it is in `pSettings`. The UA-localization incident (our `-UA` mod deleting 22 NPC
profiles) is exactly this class, and it passes the handshake today.
