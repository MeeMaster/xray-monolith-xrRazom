# Contradictions: package I, source xrr_track_b_possession.md (TB)

Full text in [xrr_track_b_possession.md](xrr_track_b_possession.md) §5.

| Id | Short form | Status |
|---|---|---|
| TB1 | Header says "DESIGN DRAFT, no code"; everything is built | settled by code |
| TB2 | Doc: pickup 4 m fuzzy fallback survives via id 0; code: id 0 ignored, "fuzzy arm retired" | settled by code |
| TB3 | Doc: avatar corpse looting opened (`IsInvOwner` wrap); code: no wrap, guide says unlootable by design | settled by code (leaves settlement mostly unexercised: open question) |
| TB4 | Doc: ids session-scoped, nothing persisted; code: sidecar stores ids, reserved across load/disconnect | settled by code (superseded by stable ids) |
| TB5 | Doc: Take-All is N round trips unless batched; code: batched per container | settled by code |
| TB6 | Doc: reservation at `xrr_on_alife_load`; code: in `xrr_on_alife_ids_restored` | settled by code (name drift) |
| TB7 | Doc: transfers via `GE_OWNERSHIP_TAKE/REJECT`; code: owner→owner via `GE_TRADE_SELL/BUY` | settled by code |
| TB8 | Doc: taken-id promotion renumbers + echo; code: not promoted, drop restates | settled by code |
| TB9 | Doc: transition keeps avatar entities; code: ids kept, entities re-materialised at CLIENT_READY | settled by code |
