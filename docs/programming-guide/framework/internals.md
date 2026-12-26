# Entity runtime internals

This page is for changes to Framework itself. Users of the entity runtime don't need it.

## Structure

`EntityWorld::Impl` owns entity and chunk storage and the structural edits (`EntityWorld.cpp`, `EntityTransaction.cpp`). It
delegates to embedded members:

| Member | Responsibility |
|---|---|
| `EntityScheduler` | Callback storage, systems, dependency validation and dispatch |
| `EntityLifecycle` | The state machine for load, init and activation, assets per entity, pending replacements, lifecycle quota |
| `EntityMaterializer` | Collection and placement operations, their tokens, materialization quota |

World definitions and snapshots are in `EntityWorldPersistence.cpp`. A commit applies command lists, advances
materializations, advances lifecycle, and then publishes the materializations that became ready. Quotas are shared by all
epochs of one rendered frame, so a large world appears over several frames.

## Identity

- An `EntityID` packs a 16-bit world incarnation, a 24-bit slot and a 24-bit generation.
- Registry IDs are 32-bit values from a bit set; zero is reserved. A recorded command keeps an ID reserved until it is
  consumed, so a stale command can't refer to a new registry.
- A creation token has 16 bits for the command list and 16 for the index. That limits a process to 65,535 live
  lists, and a list to 65,535 new entities.

## Storage

Entities with the same component types share an archetype, whose rows are stored in chunks. Chunks are indexed by archetype and
registry. All component changes to one entity in a list are combined into one migration; replacing a value without changing the
types keeps the row. Hierarchy links are `Memory::ShortPtr` to keep entity metadata small. State for required
assets and pending replacements is allocated only for entities that have it.

## Transactions

A transaction builds an overlay of the targets and the affected hierarchy, validates it completely, and only then
publishes. Reparent handlers see that overlay, including earlier commands of the same list, and write to private copies.
Archetypes are cached only after they have been validated.

Collections are copied field by field into their final chunk memory, not serialized. If a copy fails, all rows of the operation
are removed. An `IO::AssetPin` on the placement and on the collection keeps their objects through a hot reload.

## Scheduling

Explicit prerequisites are validated first. Then the scheduler adds exclusions for conflicting accesses in an order that
keeps the graph acyclic. Everything needed for one epoch is in the scheduler's arena, and chunk lists and batch jobs are in the
temporary memory of the executing fiber, so a steady state allocates nothing from the heap.

Cascade queries process batches of up to 16 root trees when parallel. The component access context of a callback is stored with
the fiber, so it survives suspension and moving to another worker.

## Change versions

Each column of a chunk has a version. Completing a traversal publishes the versions of the written columns and then advances the
cursor. Migration, activation and reparenting mark chunks as changed, so a pending change can't get lost. When the version
counter wraps, an era counter invalidates old cursors. Additions are recorded per row, which makes the addition filters exact.

## Error policy

| Situation | Reaction |
|---|---|
| Invalid content: unknown component types, duplicates, bad hierarchy or bindings | The operation fails with a message |
| Missing assets, UUID conflicts, failing hooks | The operation fails with a message and can be repeated |
| Invalid plan, reused cursor, wrong thread, foreign token | Assertion |

Cooked content must never cause an assertion.

## Tests

`FeFrameworkTests` covers the runtime, materialization, asset building and loading, persistence and input without a graphics
device. Keep it that way: tests that need transforms or graphics belong to `FeGameFrameworkTests`, see
[Testing](../testing.md).
