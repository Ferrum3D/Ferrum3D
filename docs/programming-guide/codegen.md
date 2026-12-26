# Codegen and build files

## What to run after a change

| Change | Run |
|---|---|
| Added, moved or removed a source file | `configure.bat` |
| Changed anything reflected: `FE_RTTI`, `FE_META`, fields, enums | `python scripts/codegen.py` |
| Changed a `.gpudb` file | `python scripts/codegen.py` |
| Added a reflected type in a new header | Both, `configure.bat` first |

Commit the generated `*.gen.h` and `*.gen.cpp` files together with the change. Never edit them.

## Adding source files

Add the file to the closest `CMakeLists.txt`, usually to one of these lists:

| List | Files |
|---|---|
| `PUBLIC_HEADERS` | Headers under `Public` |
| `COMMON_SOURCES` | Sources and private headers for all platforms |
| `WINDOWS_SOURCES` | Platform-specific files |
| `VULKAN_SOURCES` | Vulkan backend files |

The gameplay and editor libraries of projects find their files themselves, but still need `configure.bat` to notice new ones.

`configure.bat` configures the Visual Studio and the codegen build trees and copies `compile_commands.json` to the repository root
for clangd.

Don't add asset building to CMake. Assets are built with `ferrum`, see [Building assets](../user-guide/assets.md).

## Running codegen

Codegen parses the headers with Clang and needs Python with the packages from `scripts/requirements.txt`:

```powershell
python -m pip install -r scripts/requirements.txt
```

It reads the compile commands of the `windows-codegen` build tree, so run `configure.bat` once before the first use.

Reflected types have a UUID. Generate new ones, in upper case, with:

```powershell
python scripts/generate_uuid.py 3
```

If two types have the same UUID, codegen reports both names and stops. Usually a type was copied together with its UUID.

A new module must be added to `REFLECTION_PROJECTS` in `scripts/codegen.py`.

## Linker anchors

The engine is linked from static libraries. The linker drops object files that nothing refers to, and with them the registration
of types that are only created through reflection.

Codegen therefore writes a function `CallLinkerAnchor_<Module>` for every module, which refers to its generated file. Call it at
the entry point of each executable that needs the module's types:

```cpp
#include <GameSample/Reflection.gen.h>

int main(const int argc, const char** argv)
{
    FE::CallLinkerAnchor_GameSample();
    // ...
}
```

`GameFramework::Application` calls the anchors of the engine modules it uses. Don't write `(void)Rtti::GetType<T>()` to force
linking.
