#include <Core/Env/Process.h>
#include <Core/IO/Platform/PlatformPath.h>

namespace FE::Env
{
    IO::Path GetExecutablePath()
    {
        return Platform::GetExecutablePath();
    }
} // namespace FE::Env
