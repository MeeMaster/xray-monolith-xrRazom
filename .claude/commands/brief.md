Research the task described in $ARGUMENTS and produce a self-contained implementation brief for a junior-mid developer (or external LLM). Do NOT implement anything — research and write the brief only.

## Research phase

Use Grep, Glob, and Read to gather everything needed:
- Find the files and exact line ranges that must be changed
- Locate the closest existing pattern/template to follow (prefer copy-paste over invention)
- Identify all project-specific constraints that apply

## Brief format

Output a markdown document with these sections:

### Task
One paragraph: what needs to be done and why.

### Files to change
For each file: path, what to add/change, and the exact anchor (function name or line range) where the change goes.

### Template to follow
Paste the shortest existing code block that serves as the model. Label it clearly (e.g. "copy this pattern from `xrr_net_manager_send.cpp:142`").

### Constraints (must not violate)
Bullet list of hard rules for this codebase:
- u64 values must not be passed directly via luabind — wrap in a u32 pair or use the existing helper
- Never use Local() / Remote() to gate NPC logic — use xrr_is_mirror_npc(id) from xrr_engine_bridge.h
- XrrMsgType messages require symmetry across 4 locations: enum entry, writer (xrr_net_manager_send.cpp), reader+dispatch (xrr_net_rpc.cpp), Lua handler
- Writer field order must exactly match reader field order
- No new string-eval RPC calls (no loadstring / dofile in net handlers)
- Never edit D:/Games/.../gamedata — edits go in repo at xrRazom/gamedata/scripts/
- Add only the task-required constraints; omit any that don't apply

### Acceptance criteria
Bullet list: what the implementation must do / not do to be considered correct.

### Out of scope
Anything the implementer should explicitly NOT touch.
