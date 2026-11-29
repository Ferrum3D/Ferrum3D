# Scripting

`FeScripting` runs Luau with the engine's allocator. It is built in shipping configurations, so gameplay scripts can use it
later; the development API (commands, entities, undo) lives in `FeDevTools` and is never registered in gameplay VMs.

## VM

`Scripting::VM::Create` opens the standard libraries, registers `print` (to the engine log), `wait`, `require`, `vec`, `quat`
and `euler`, then the `Library` list of its `VMDesc`, runs their Luau preludes and makes every global read-only
(`luaL_sandbox`).

- Every script started with `Start` runs as a coroutine on its own thread, with globals of its own over the read-only ones.
  Scripts started in an `EnvironmentID` share that environment's globals, like the lines typed into a console.
- `Resume` runs a script until it yields, finishes or fails; `wait(frames)` suspends it and `Tick` resumes it after that many
  ticks. A `ScriptListener` is told about every resume. `SetYieldAllowed` forbids waiting, e.g. inside a transaction.
- A script that runs longer than `VMDesc::m_timeoutMilliseconds` without waiting fails.
- `require("@alias/name")` and `LoadFile("@alias/name")` load `name.luau` from the directory of a `ModuleAlias`. Modules run
  once, in globals of their own, and must not wait. Compiled bytecode is cached by the hash of the source.

Luau errors unwind native frames with C++ exceptions, and engine code is compiled without them, so destructors of native
locals do not run when an error passes through. Native functions do their work in helpers that return a message and raise
the error only after every local with a destructor is gone.

## Values

`Scripting::Push` and `Scripting::Read` convert reflected values by `Rtti::TypeShape`:

| Shape | Luau |
|---|---|
| Scalar | number or boolean; integers are range checked |
| Enum | the value name without the `k` prefix; reads also accept `kName`, the display name and numbers |
| String | string (UTF-8 is validated) |
| Handle | UUID string; reads also accept type names and values with a `uuid` field |
| Struct | table keyed by field names without `m_` and with a lowercase first letter; transient, static and pointer fields are left out |
| Sequence, fixed array | array |
| Variant, dynamic | the held value; struct values carry a `type` field that names their type |
| `Vector3`, `PackedVector3F` | `vector` |
| `Quaternion` | `quat` userdata; reads also accept Euler angles in degrees as a vector |
| `Transform` | `{ translation = vector, rotation = quat, scale = number }` |
| `Vector2`, `Vector4`, `Color4F` | `{ x, y }`, `{ x, y, z, w }`, `{ r, g, b, a }` |

Reading a table changes only the fields it names. Errors name the path of the value that did not convert, e.g.
`leaves[2].count: expected number, got string`. `FindType` resolves qualified names, unqualified names and short names
(`TransformComponent` is `Transform`), optionally among the types a `TypeFilter` accepts. `AppendTypeAnnotation` writes the
Luau type of a reflected type for declaration files.
