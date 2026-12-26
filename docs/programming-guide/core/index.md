# Core

FerrumCore (`FeCore`) is the runtime library below every other module: memory, containers, jobs, files, reflection,
serialization and math. It has no engine or graphics concepts. Its public headers are in `FerrumCore/Public`, under `Core/`
and `festd/`.

## Which page do I need?

| I want to | Read |
|---|---|
| Allocate memory or pick an allocator | [Memory](memory.md) |
| Choose a container or string type, format or parse text | [Containers and strings](containers-and-strings.md) |
| Protect shared data, start a thread | [Threading](threading.md) |
| Run work in parallel or wait for it | [Jobs and fibers](jobs.md) |
| Assert, log or profile | [Diagnostics](diagnostics.md) |
| Write an entry point, use interned names, read the command line | [Environment and modules](environment.md) |
| Read and write files, paths and pipes | [Files and streams](io.md) |
| Load assets, refer to them, react to hot reload | [Asset manager](asset-manager.md) |
| Make a type visible to the editor, assets and scripts | [Reflection](reflection.md) |
| Save and load values | [Serialization](serialization.md) |
| Work with vectors, matrices, rotations and UUIDs | [Math](math.md) |
| Measure time or work with dates | [Time](time.md) |

The [API reference](../../api-reference/core.md) lists every type and function of the module.

## Rules that apply everywhere

- Nothing allocates through the CRT. Use `festd` containers and the functions in `Core/Memory/Memory.h`, see
  [Memory](memory.md).
- The engine compiles without C++ exceptions. Fallible functions return a result code, `festd::expected` or an empty value;
  programming errors assert, see [Diagnostics](diagnostics.md).
- Work runs on job fibers. Code on a fiber must not block its thread for long, see
  [Threading](threading.md#choosing-a-lock).
