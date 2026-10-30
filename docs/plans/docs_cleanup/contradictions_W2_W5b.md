# Contradictions: W2, wave 5 part 2 (§5.6 to the end)

Only contradictions that matter for the current guide or a living doc. Source-internal ones are in the
ledger `xrr_wave5_creature_adoption_part2.md` §5. No `world_sync_creatures.md` statement was found wrong
by this part (omissions are `[missing]` in the ledger).

| # | Source | Doc says | Code does (anchor) | Settled? |
|---|---|---|---|---|
| 1 | `designs/architecture/xrr_gns_lane_separation.md` (stays), motivation bullet 2 | Cites wave5 lines 1459-1467 as having "explicitly named `ConfigureConnectionLanes` as the instrument and rejected building it speculatively" | Wave5 there rejected a reliable + chunked state bulk and only noted `ConfigureConnectionLanes` is uncalled. The backed fact lives in code: comment on `xrr::idspace::LEASE_INITIAL` (`core/xrr_id_space.h`) — the initial grant must cover a join drain because a refill rides the same reliable FIFO; `ConfigureConnectionLanes` has no call in `src/` | Yes, by code. Replace the cite with that anchor; the §6 "held in reserve" framing can stand without the link |
