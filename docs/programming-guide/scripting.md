# Scripting

`FeScripting` runs [Luau](https://luau.org) with the engine's allocator. It is part of shipping builds, so games can use it for
gameplay scripts. The development API with commands, entities and undo belongs to [DevTools](devtools.md#scripts) and is never
available to gameplay scripts.

How to *write* scripts for the console and the editor is described in [Console and scripts](../user-guide/scripting.md).

## Creating a virtual machine

`Scripting::VM::Create` opens the standard libraries and adds `print`, `wait`, `require`, `vec`, `quat` and `euler`. Then
it registers the libraries in the `Scripting::VMDesc` and makes all globals read-only.

- Every script is a coroutine with its own globals above the read-only ones. Scripts that are started in the same
  environment share their globals, like the lines typed into a console.
- `Resume` runs a script until it waits, finishes or fails. `Tick` resumes scripts whose `wait(frames)` is over.
- A script that runs too long without waiting is stopped with an error, after ten seconds by default.
- `require("@alias/name")` loads `name.luau` from the directory of a `Scripting::ModuleAlias`. A module runs once and must not
  wait.
- Use one virtual machine from one thread at a time.

## Exposing functions

Add a `Scripting::Library` with a registration function, and optionally helpers written in Luau.

!!! warning "Errors skip destructors"
    Luau reports errors with C++ exceptions, but the engine is compiled without them. When an error leaves a native function,
    the destructors of its local variables don't run. Do the work in a helper that returns an error message, and raise the
    error after every local with a destructor is gone.

## Converting values

`Scripting::Push` and `Scripting::Read` convert any [reflected](core/reflection.md) value according to its shape. No code per type
is necessary.

| C++ | Luau |
|---|---|
| Numbers, `bool` | Number, boolean; integers are range-checked |
| Enum | Name without the `k` prefix. Reading also accepts `kName`, the display name and numbers. |
| String | String |
| Asset link, entity reference and other handles | UUID string. Reading also accepts type names and values with a `uuid` field. |
| Struct | Table. Field names lose `m_`. Transient, static and pointer fields are left out. |
| Array, vector | Array |
| Variant, `Rtti::Any` | The value it holds; structs carry a `type` field |
| `Vector3`, `PackedVector3F` | `vector` |
| `Quaternion` | `quat`; reading also accepts Euler angles in degrees as a vector |
| `Transform` | `{ translation = vector, rotation = quat, scale = number }` |
| `Vector2`, `Vector4`, `Color4F` | `{ x, y }`, `{ x, y, z, w }`, `{ r, g, b, a }` |

Reading a table changes only the fields it names, so read into a value with sensible defaults. An error message contains the
path of the value, such as `leaves[2].count: expected number, got string`.
