# Contradictions: package M (modding_guide.md + lua_api.md)

Index of the four group files; each holds the full doc-says / code-does pairs with anchors.

| File | Scope | Pairs |
|---|---|---|
| `contradictions_M_SE.md` | `designs/architecture/xrr_script_event_channel.md` + modding §7 + its lua_api rows | 11 (SE1–SE11) |
| `contradictions_M_MG1.md` | modding_guide §1–§5.7 | ~15 |
| `contradictions_M_MG2.md` | modding_guide §6, §8–§11 | 11 |
| `contradictions_M_API.md` | lua_api.md | 17 |

## The ones that need a decision, not just a wording fix

1. **`xrr_local_` pstor prefix** (MG1 §5.4, API §3a). Docs: "never crosses the wire". Code: the prefix
   is tested only by `pstor_strip_key` (`sync/xrr_pstor_serialize.cpp`), whose sole caller is
   `write_npc_pstor_blob` (`net/xrr_rpc_npc_trade.cpp`); `snapshot_capturable`
   (`sync/xrr_peer_pstor.cpp`) sends a peer's `xrr_local_` keys to PeerDb like any own key. Either the
   docs change or the code gets a skip — user decision (asked in phase 2).
2. **Script-event in-game status** (SE ledger §4): only host → one peer has run. User asked.
3. **`-overlaypath` for one-install co-op testing** (E handoff M25): exists in code, never tried. User asked.

## Settled §6 rows

- modding §5.2 / §5.7 "blob applies last, at join" → assigned whole once at world create
  (`XrrPendingRestore::inject_at_world_create`), over the gear's riders, then the 5 s sweep is a second
  writer. Rule stands, reason rewritten.
- modding §5.6 manifest read "when the first peer joins" → `ensure_armed`: first rotation tick with a peer,
  a touch, or the first join push.
- lua_api PeerVar/pstor paragraph → 5 s to PeerDb, disk only at a host save; see 1 above for the prefix.
- lua_api `xrr_squad_pda_shows` "monster" → `classify_squad` drops monster/zombied squads; never asked.
