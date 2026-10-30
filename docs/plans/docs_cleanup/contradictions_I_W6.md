# Contradictions: package I, xrr_wave6_reparent_verb.md

Detail in [xrr_wave6_reparent_verb.md](xrr_wave6_reparent_verb.md) §5.

| Id | Short form | Status |
|---|---|---|
| W6-1 | doc "DESIGN DRAFT, NO CODE", proto 65; code built, slots unnumbered | settled by code |
| W6-2 | doc `CONTAINER_SNAPSHOT` set statement; no such slot, `CONTAINER_READY` carries no items | settled by code |
| W6-3 | doc `JOIN_WORLD_ITEMS` keeps slot 0x12; no such slot, world rides rows | settled by code |
| W6-4 | doc: avatar-loot Take All fresh-mints in `xrr_promote_leased_id`; code now refuses a taken id | settled by code |
| W6-5 | doc: verb returns bool, changes nothing on failure; code `XrrMoveResult` + `host_stated` | settled by code |
| W6-6 | doc: verb forces `flCanSave = FALSE`; code sets TRUE on an applied move | settled by code |
| W6-7 | doc: `mirror_map` rows, `s_pending_peer_destroys` survives; neither exists | settled by code |
| W6-8 | doc: corrective container re-send kept for divergence; code restates via `xrr_restate_item_to_sender` | settled by code |
| W6-9 | doc: two sentinels; code has a third, `XRR_PARENT_OWN_ACTOR` | settled by code |
| W6-10 | doc: player-dummy guard on the corpse-open arm ships with the wrap removal; guard never added | open (user question, suspected defect) |
