# Queries and scheduling

A system does not touch components in its `Update` function. It *describes* queries, and the world runs them later, in
the order and with the parallelism that their declared accesses allow.

```cpp
void MovementSystem::Update(Framework::EntityUpdateContext& context)
{
    const auto reset = Framework::Query<AccumulatedForce>::Create().Traverse(
        context, Framework::Phases::PreUpdate, [](AccumulatedForce& force) {
            force = {};
        });

    Framework::Query<const Velocity, Position, const Drag*>::Create()
        .SetPrerequisites({ reset })
        .Traverse(context, Framework::Phases::Update,
                  [](const Velocity& velocity, Position& position, const Drag* drag) { /* ... */ });
}
```

`Traverse` returns immediately. Anything a callback captures by reference must live until `EndUpdate`.

## Terms

| Term | Callback argument | Matches |
|---|---|---|
| `const T` | `const T&` | Entities with an active `T`, read only |
| `T` | `T&` | The same, writes `T` |
| `const T*`, `T*` | Pointer | Optional, null if absent |
| `Parent<const T>` | `const T&` | The component of the direct parent |
| `Parent<const T*>` | Pointer | The same, null for roots and parents without `T` |
| `Without<T>` | None | Entities without `T` |

The callback can also take `Entity&` as its first parameter. Looking up a component through it is allowed only for types that
the query declares.

Declare `const` wherever you don't write. A writing term marks the data as changed, which makes every consumer of
the changes run, and it prevents other queries from running at the same time. If a callback often leaves the value as it is,
return `Framework::QueryWriteResult::kChanged` or `kUnchanged` from it.

## Order

1. **Phases.** Each traversal belongs to a phase. The application decides the order of phases by the order in which it calls
   `SchedulePhase`; their names don't imply one. Declare a phase with `FE_DECLARE_ENTITY_PHASE`.
2. **Prerequisites.** `SetPrerequisites` orders a traversal after others.
3. **Access.** Two traversals in the same phase that access the same component, at least one of them writing, never overlap.
   Their order is unspecified unless you add a prerequisite.

`ScheduleStage` and `RecordStage` insert work without a query, such as rendering preparation.

Data that is not a component is invisible to the scheduler. Protect captured objects and services yourself, or order the
traversals.

## Execution policy

| `Framework::ExecutionPolicy` | Runs |
|---|---|
| `kSequential` | On one worker. Other traversals of the same system wait. |
| `kParallel` | Many rows at the same time. The callback must only write its own entity. |
| `kMainThread` | On the main thread, for scenes and platform objects that need it |

For work that depends on the parent's result, use `Framework::CascadeQuery`. It finishes a level of the hierarchy before it
starts the next one.

A callback runs on a job fiber. It must not wait for work that depends on its own completion.

## Change tracking

Give a query a `Framework::ChangeCursor` to visit only what changed since the cursor was last used:

```cpp
Framework::Query<const Position>::Create()
    .SetChangeCursor(m_changes) // A member of the system
    .Traverse(context, Framework::Phases::PostUpdate, [](const Position& position) { /* ... */ });
```

- Use one cursor per query and keep it as a member. Sharing it between two queries is an error.
- Tracking works on chunks of entities, so the callback can also see unchanged ones. It must tolerate that.
- With `SetFilter(QueryFilter::kAddedComponents)` the query visits entities on which one of the queried components newly
  appeared; `kNewEntities` visits entities that are new. These filters are exact. Replacing a value is not an addition.

## Fixed steps

`WorldSystem::Update` runs once per frame and `WorldSystem::FixedUpdate` in steps of 1/60 second, before the frame's
update. A frame runs at most eight steps and drops the time beyond that, so a slow frame can't cause ever slower
ones. Put simulation in `FixedUpdate`, and anything that follows the display, such as cameras, in `Update`.

`EntityWorld::RunFixedUpdates` accumulates the time. Fixed steps and frames have separate schedules, and an application
can override both, see [GameFramework](../game-framework/index.md#the-frame).

## World time

`EntityUpdateContext::m_deltaSeconds` is zero while the world is paused. `m_unpausedDeltaSeconds` continues, for tools such as
the editor camera. `Framework::WorldTimeService` gives services and components the same values.

## Finding mistakes

A plan that violates the rules is a programming error and asserts: a phase that was never scheduled, a cycle, a shared
cursor. Run with `--ecs-validation` to check access declarations and dependencies before each execution, also in
release builds. `GetScheduleDiagnostics` and `GetScheduleConflicts` report why traversals could not overlap.
