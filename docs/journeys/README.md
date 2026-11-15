# Journeys

Post-mortems: how a hard problem was worked out, kept for the dead ends as much as the answer.
The mechanisms they ended with are documented in the guides. **⚠** marks a journey whose code
references have drifted from the tree.

| Journey | What it was |
|---|---|
| [monster_locomotion_journey.md](monster_locomotion_journey.md) | Monster animation sync on mirrors, and why the stream carries inputs, not outputs |
| [physics_push_sync_journey.md](physics_push_sync_journey.md) ⚠ | Physics prop push sync and the ODE asymmetry |
| [xrr_mirror_story_identity.md](xrr_mirror_story_identity.md) | Why a mirror lost its story id to the task shadow NPC, and the fix |
| [xrr_se_mutation_analog_drift.md](xrr_se_mutation_analog_drift.md) | se_object mutation floods from drifting lamp fuel, fixed by a shape-crc gate |
| [xrr_sequencer_input_receiver_lifetime.md](xrr_sequencer_input_receiver_lifetime.md) | A `CUISequencer` dangling input receiver crash after a level change |
