# Building the engine

## Requirements

- Windows 10 or 11, 64-bit
- Visual Studio 2026 with the C++ desktop workload, and CMake
- A processor with AVX2 and F16C
- A GPU with Vulkan 1.3 and mesh shaders: NVIDIA Turing, AMD RDNA2 or newer
- Python 3, only for [codegen](../programming-guide/codegen.md) and this documentation

Other dependencies are in the repository. There are also presets for Clang on Windows and Linux, but the platform layer is
complete only for Windows.

## Configuring

```powershell
./configure.bat
```

This creates two build trees under `cmake-build`: `windows-debug-msvc` with the Visual Studio solution, and `windows-codegen`,
which code generation and clangd read. Run it again after adding or removing source files.

## Compiling

Open `cmake-build/windows-debug-msvc/Ferrum3D.slnx` in Visual Studio, or build a target from the command line:

```powershell
cmake --build cmake-build/windows-debug-msvc --config Debug --target GameSample
```

| Target | Result |
|---|---|
| `GameSample` | The sample game with the editor and asset tools, `GameSample/<config>/ferrum.exe` |
| `FerrumCli` | The engine's own `ferrum.exe`, for projects without gameplay code |
| `Fe...Tests` | Tests, see [Testing](../programming-guide/testing.md) |

## Configurations

| Preset | Use |
|---|---|
| `windows-debug-msvc` | Daily work. Its tree also contains the configurations `RelWithDebInfo` and `Release`. |
| `windows-release-msvc` | Optimized development build |
| `windows-shipping-msvc` | What players get: no editor, console or asset tools |

Configure other presets once with CMake:

```powershell
cmake --preset windows-shipping-msvc
```

### Shipping builds

A shipping executable contains its `project.json` and rejects `--project`. It looks for the asset directory relative to
*itself* and reads shaders from the packages in the catalog. To make a distributable game:

1. Build all assets, see [Building assets](assets.md).
2. Compile the shaders ahead of time with `ferrum build-shader-cache` from a development build. The game must have been
   played before, because development builds record the shaders that they need.
3. Build the shipping preset.
4. Put the built assets next to the executable, at the path from `project.json`.
