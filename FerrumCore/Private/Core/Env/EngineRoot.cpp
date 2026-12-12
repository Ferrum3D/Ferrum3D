#include <Core/CLI/CommandLine.h>
#include <Core/Env/EngineRoot.h>
#include <Core/IO/BaseIO.h>
#include <Core/Logging/Logger.h>

namespace FE::Env
{
#if FE_DEVELOPMENT
    namespace
    {
        [[nodiscard]] bool IsEngineRoot(const festd::string_view directory)
        {
            return IO::File::Exists(IO::Path{ directory } / kEngineRootMarker);
        }


        [[nodiscard]] IO::Path FindEngineRoot()
        {
            if (const festd::optional<festd::string_view> option = Cli::GetValue("--engine-root"))
            {
                const IO::Path root = IO::NormalizePath(IO::GetAbsolutePath(*option));
                if (IsEngineRoot(root))
                    return root;

                Logger::LogWarning("'{}' passed with --engine-root has no {} marker", root, kEngineRootMarker);
                return {};
            }

            IO::Path root;
            const IO::Path executableDirectory = IO::NormalizePath(IO::Directory::GetExecutableDirectory());
            IO::TraversePathUpwards(executableDirectory, [&root](const festd::string_view directory) {
                if (!IsEngineRoot(directory))
                    return true;

                root = directory;
                return false;
            });

            return root;
        }
    } // namespace


    const IO::Path& GetEngineRoot()
    {
        static const IO::Path root = FindEngineRoot();
        return root;
    }
#endif
} // namespace FE::Env
