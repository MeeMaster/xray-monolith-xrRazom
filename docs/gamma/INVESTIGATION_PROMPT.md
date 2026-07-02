# Kickoff prompt — GAMMA broad compat investigation

Paste the block below into a fresh session with BOTH the repo and the GAMMA folder mounted.

---

Run the broad GAMMA compatibility investigation for xrRazom.

**Read first (in this order), then follow them — they are the spec:**
1. `docs/gamma/INVESTIGATION_GUIDE.md` — method, verdict vocabulary (SAFE / VERIFY / REVIEW / BLOCKER-CANDIDATE), category→tier table, subagent brief template, cross-cutting questions.
2. `docs/gamma/HOOK_SURFACE.md` — every vanilla surface xrRazom hooks, by tier. Subagents judge collisions against this.

**Environment — Windows. Use Windows-native tooling only:**
- PowerShell for all filesystem work: `Get-ChildItem`, `Select-String`, `Get-Content -TotalCount N`. No bash/WSL assumptions, mind `'` in the GAMMA path — quote it.
- GAMMA root: `D:\GAMMA\.Grok's Modpack Installer\G.A.M.M.A`
- GAMMA's own patches (supersede mod files): `D:\GAMMA\.Grok's Modpack Installer\G.A.M.M.A\modpack_patches`
- Treat all GAMMA paths as **read-only**.

**Context budget — GAMMA is huge (400+ mods). Hard rules:**
- Never recurse-list the whole GAMMA tree. Start from the modlist / mod folder names only.
- Per mod: name → category → default tier first. Open files only when the guide's escalation rules demand it, and then only targeted checks: `Get-ChildItem <mod>\gamedata\scripts` (existence + names), `Select-String` for the specific HOOK_SURFACE targets, `Get-Content -TotalCount 40` for headers. Never read whole script files unless the mod is already REVIEW/BLOCKER-CANDIDATE.
- Fan out with parallel Explore/general-purpose subagents, each owning a contiguous slice of the modlist (~40–60 mods per agent). Each subagent prompt must embed the brief template from INVESTIGATION_GUIDE.md and the "escalate only on evidence" workflow, and must return ONLY the result table rows plus flagged file paths — no file dumps.
- You (orchestrator) do not read mod files yourself; you aggregate.

**Phase order:**
1. Locate the authoritative modlist (MO2 profile `modlist.txt` or equivalent under the GAMMA root) and enumerate mod names + load order. This alone defines the slices.
2. Answer the 5 cross-cutting questions from the guide (deployment/VFS collision order, engine parity vs our modded exes, fingerprint viability, mirror scheme-suppression audit, DRX drift). Engine parity and mirror audit read from THIS repo, not GAMMA — cheap. These may be delegated to 1–2 dedicated subagents in parallel with phase 3.
3. Fan out modlist slices to subagents. Categories with SAFE defaults (textures, sounds, texts) should cost near-zero tokens — verdict from the name/folder shape unless something looks scripted.
4. Aggregate into `docs/gamma/INVESTIGATION_RESULTS.md`: one table (Mod | Category | Verdict | Colliding files/functions | Rationale), sorted BLOCKER-CANDIDATE → REVIEW → VERIFY → SAFE, plus a summary section with counts and the answers to the cross-cutting questions.

**Discipline:** inventory + verdicts only — no fixes, no code changes, no commits. Uncertain → REVIEW with the open question stated. Every non-SAFE verdict must cite exact file paths.
