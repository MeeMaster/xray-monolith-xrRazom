# xrRazom documentation

xrRazom adds peer-to-peer co-op to S.T.A.L.K.E.R. Anomaly. Find your starting point below; each
folder has its own index. The [glossary](glossary.md) defines the terms the docs use (host, peer,
mirror, avatar, row, lease, item fact, …).

## Playing

- [Download](https://www.moddb.com/mods/xrrazom-stalker-anomaly-co-op) the latest release from ModDB.
- [Hosting guide](guides/hosting_guide.md): install a release, host or join a session, settings,
  join errors.
- [Release notes](release/README.md): what changed in each version. The ModDB page sources and
  their generator are in [moddb/](moddb/README.md).

## Making a mod work in co-op

- [Modding guide](guides/modding_guide.md): which machine runs what, and how to patch for it.
- [Lua API](guides/lua_api.md): everything xrRazom exports to scripts.
- [GAMMA support](gamma/README.md): which GAMMA mods work, and the per-mod notes.

## Contributing

- [CONTRIBUTING.md](../CONTRIBUTING.md): the rules a change must meet.
- [Code architecture](guides/code_architecture.md): how the C++ is cut.
- [Known debt](known-debt.md): structural debt that is known and not fixed yet.

## How it works

- [Guides](guides/README.md): each co-op subsystem (world sync, players, NPCs, items, quests,
  vehicles, UI), with its decisions and known gaps.
- [Engine reference](engine/README.md): engine and vanilla behaviour by subject, with what xrRazom
  adds.

## Plans and history

- [Designs](designs/README.md): work not yet built, with status.
- [Plans](plans/README.md): suspected defects and audits waiting for a fix pass.
- [Multithreading track](mt/README.md): standing decisions and the upstream engine merge record.
- [Performance](perf/README.md): measurements and optimization plans.
- [Journeys](journeys/README.md): post-mortems of hard problems.

## Upstream engine docs

From the Modded Exes engine, kept as upstream ships them: [axr_main.md](axr_main.md) (callback
ordering), [DXML.md](DXML.md), [shader_bus.md](shader_bus.md). The full feature list and changelog
are in [README-modded-exes.md](../README-modded-exes.md).

## Conventions

- **†** marks a claim or status not confirmed in-game. **⚠** marks a doc that has drifted from the
  code.
- A folder's index is the source of truth for its docs' status, not the doc's own header. A change
  to a doc's state updates its row in the same commit.
