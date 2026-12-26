# Environment and modules

## Entry points

A game project's `main` calls `FerrumCli::Main`, which does everything on this page; see
[Projects](../../user-guide/projects.md). Other executables, such as tests and tools, initialize the environment themselves:

```cpp
int main(const int argc, const char** argv)
{
    CallLinkerAnchor_Core();

    Env::ApplicationInfo info;
    info.m_name = "AssetInspector";
    Env::Init(info, argc, argv);

    const int32_t result = Run();

    Env::Shutdown();
    return result;
}
```

The parts of Core that everything depends on, such as the heap and the name table, initialize themselves before `main`. So
global variables of type `Env::Name` are fine.

Libraries are linked statically, and the linker drops object files that nothing refers to, including the ones that register
reflected types. The generated `CallLinkerAnchor_<Module>` functions keep them; see
[Codegen](../codegen.md#linker-anchors).

## Command line

Commands and options are reflected types, described in [Command line](../command-line.md). Low-level code that has no access
to the parsed command can test for a flag with `Cli::Check` or read a value with `Cli::GetValue`. Such an option must still
be declared by a command, because commands reject options they don't know.

## Processes, libraries and paths

- `Env::Process` starts another program and `Env::GetExecutablePath` returns the path of this one.
- `LibraryLoader` loads a dynamic library and finds its functions.
- `Env::GetEngineRoot` returns the source tree from which a development executable was built. Shipping builds have none, so
  code that uses it needs another source of the same data; see [Materials and shaders](../graphics/materials.md#where-shaders-come-from).

## Processor requirements

The engine is compiled for processors with AVX2 and F16C and stops with an error message on others. `Platform::CpuInfo`
reports the features of the current processor.

## Build configurations

| Macro | Meaning |
|---|---|
| `FE_DEVELOPMENT` | Set in every build except shipping ones. Hot reload, the editor, commands and the console exist only with it. |
| `FE_DEBUG` | Unoptimized build with debug checks |
| `TRACY_ENABLE` | Profiling is compiled in |

A release build is still a development build. Only the shipping preset turns `FE_DEVELOPMENT` off.
