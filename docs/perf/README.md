# Performance

Measurements, audits and optimization plans. Captures are records of one run; their numbers hold
for that build and setup.

Status: `proposed` (designed, not built), `implemented`, `abandoned`, or `reference` (a measurement or audit, no lifecycle). When a
doc's state changes, update its row here.

| Doc | Status | What it is |
|---|---|---|
| [80_steady_state_host_cost.md](80_steady_state_host_cost.md) | reference | Host frame cost with one peer on GAMMA, and where the milliseconds went |
| [81_host_optimization_ladder.md](81_host_optimization_ladder.md) | implemented | The ordered host optimizations W1–W9 built from report 80 |
| [82_avatar_inventory_dematerialization.md](82_avatar_inventory_dematerialization.md) | abandoned | Not materializing the avatar's inventory: dependency map and candidate design |
| [83_complexity_audit.md](83_complexity_audit.md) | reference | Code-only sweep for algorithmic-complexity hot spots |
| [86_optick_host_captures_2026-09-15.md](86_optick_host_captures_2026-09-15.md) | reference | Optick captures: solo, peerless host and one-peer host |
| [87_gamma_coop_profile_2026-11-10.md](87_gamma_coop_profile_2026-11-10.md) | reference | Scripted GAMMA co-op profile: host cost by peer position and across a transition |
| [88_enemy_eval_cost.md](88_enemy_eval_cost.md) | reference | How `is_enemy` runs per NPC, the Guards Spawner listener, and candidate fixes (unmeasured) |
| [89_container_spawn_hitch.md](89_container_spawn_hitch.md) | proposed | Stash boxes and trader restocks spawn whole in one frame past the spawn budget, and the fix |
