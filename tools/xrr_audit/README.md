# Code audits behind the session-structure design

Dev-only. The analyses that
[docs/designs/architecture/xrr_session_structure.md](../../docs/designs/architecture/xrr_session_structure.md)
is built on: eleven reports and the data tables two of its migration tracks need. Everything here
describes the tree at `bee90da32` (`develop-mt`).

The reports are analysis output, not maintained documentation. They keep line numbers and first
person, and they were reconciled into the design: where a report and the design disagree, the
design is the later reading. This folder goes when that design is built.

**The scripts that measured the code are not in the repository.** The reports name them (`parse.py`,
`analyze.py`, `scan.py`, `life_build.py`, `dep_audit.py` and others) and quote the commands behind
each count; what is kept here is their output.

## What is here

| Report in `reports/` | What it answers | Data kept beside it |
|---|---|---|
| `audit_guards_sync.md` | every role, session, null and liveness guard in `sync/`, the entry point each is reached from, and for each guard the caller that already proves it | `guards/proofs.txt`, `guards/proofs_f.txt` (per-function proofs), `guards/chains.txt` (stacked guards), `guards/defred.txt` (session tests implied by a role test), `guards/tables.md` |
| `audit_guards_net.md` | the same for `net/`, `player/`, `mirror/`, `ai/`, `core/`; when the manager can be null; the bridge predicates | `guards_net/na_appendix.md`, `guards_net/na_stack.txt`, `guards_net/na_q7.txt` |
| `audit_lifecycle_matrix.md` | which module is ticked and reset at which seam | `state/lifecycle_funcs.txt`, `state/reset_names.txt`, `state/locals.txt`, `state/static_seams.tsv` |
| `audit_state_lifetimes.md` | the intended lifetime of every file static, and what each reset step does | `state/life_class.txt` (the hand classification), `state/life_statics.tsv` (one row per static), `state/life_funcs_table.md` (every reset step, classified), `state/life_item6.tsv` |
| `audit_dispatch_flow.md` | the inbound path, and what each handler decides by hand | `dispatch/multi.txt` (message types sent at more than one reach or reliability) |
| `audit_engine_boundary.md` | the bridge predicates, double guarding across the boundary, hunk sizes | `engine_boundary/guards_table.txt` |
| `audit_dependency_graph.md` | the include graph and what each file takes from the manager | — |
| `audit_lua_side.md` | role tests, scope flags and patch wiring in the scripts | — |
| `audit_design_review.md` | the network architecture design checked against the tree | — |
| `audit_state_space.md` | every lifecycle flag with its writers and readers; the peer's world-entry state machine | — |
| `audit_tick_roles.md` | for every call in `XrrNetManager::update`, the situations in which it can have work | — |

The reports name the data folders by the names they had when the audits ran: `sync_audit` is
`guards/`, `netaud` is `guards_net/`, `eb` is `engine_boundary/`, and "the scratchpad" is the folder
of that audit.

## What to trust

The parsers behind these tables are heuristic: functions are found by brace matching, and the call
graph resolves callees by name. Each report ends with "What I did not check", and that list is part
of the result. A proof in `guards/proofs.txt` says that every caller the graph found had already
tested the fact; a call through a stored lambda or a function pointer can be missing from the graph,
so a guard is deleted only after the callers its proof names are read on the tree of the day.

`state/static_seams.tsv` comes from a pass that resolved callees by their last identifier and
over-connects generic names; the "reset today" column of `state/life_statics.tsv` was recomputed and
is the one to use.
