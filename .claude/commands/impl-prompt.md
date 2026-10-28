---
description: Research a task and write a self-contained implementation prompt for another session or model; implements nothing.
---

Research the task described in $ARGUMENTS and produce a self-contained implementation prompt. Do NOT implement anything — research and write the prompt only.

## Research phase

Use Grep, Glob, and Read to gather everything needed:
- Find all files and exact line ranges that must be changed
- Identify the nearest existing pattern in the codebase to follow (no invention)
- Confirm every include, function signature, and enum value before referencing it

## Prompt format

Output a single markdown document with these sections:

### Bug / Task
One paragraph: what is broken or missing, and what the user observes.

### Root cause
The call chain from symptom to origin. Name each function and file:line. No code blocks.

### Fix approach
One paragraph describing the strategy. No code blocks.

### Wire format change (if applicable)
Table or compact list only: field name, type, new values or sentinel. No code blocks.

### Files to change
For each file, one sub-section:

**`path/to/file.cpp`**
- Function: `FunctionName()` at line N
- What to add/change: plain-English description of the logic
- Pattern to follow: `other_file.cpp:FunctionName` lines M–P (read it yourself)
- Required includes: list only if not already present

### Constraints (must not violate)
Bullet list. Include only constraints that actually apply to this task:
- `u64` values must never cross luabind as `double`/`lua_Number` — use the decimal-string helpers in `core/xrr_lua_call.h` (`xrr_lua_push_u64_str` / `xrr_str_to_u64`)
- Never use `Local()` / `Remote()` to gate NPC logic — use `xrr_peer_world()` in creature-class code, `xrr_is_npc_mirror(obj)` / `xrr_is_remote_authored(obj)` elsewhere, from `xrRazom/core/xrr_engine_bridge.h`
- `XrrMsgType` messages require symmetry: enum entry in `xrr_net_rpc.h`, writer in `xrr_net_manager_send.cpp`, reader+dispatch in `xrr_net_rpc.cpp`. Lua handler only when Lua needs to act on it.
- Writer field order must exactly match reader field order
- No new string-eval RPC calls
- Never edit `D:/Games/.../gamedata` — edits go in repo at `xrRazom/gamedata/scripts/`

### Acceptance / verification
- Log line to watch for: exact `[xrRazom]` trace string(s) that confirm the path was hit
- Visual/behavioural pass criteria: what the tester observes in-game

### Out of scope
Anything the implementer must explicitly NOT touch.

## Rules for this skill

- **No large code blocks.** Refer to existing code by `file:function:line-range` instead of pasting it. The implementer reads it themselves.
- Implementation instructions describe logic in plain English or short pseudocode — not copy-paste templates.
- Every file path, function name, and line number must be verified by reading the actual source before writing the prompt.
- Keep each section tight. The implementer is capable; they need location and intent, not a transcript.
- **Output format:** Write the final prompt inside a new file under .tasks project's root folder, markdown formatted.
