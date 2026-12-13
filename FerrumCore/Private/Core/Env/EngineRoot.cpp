#include <Core/Env/EngineRoot.h>
#include <Core/IO/BaseIO.h>
#include <Core/IO/FileStream.h>
#include <Core/Logging/Logger.h>

namespace FE::Env
{
#if FE_DEVELOPMENT
    namespace
    {
        [[nodiscard]] bool IsLineBreak(const char character)
        {
            return character == '\n' || character == '\r';
        }


        [[nodiscard]] IO::Path ReadEngineRoot()
        {
            const IO::Path file = IO::Directory::GetExecutableDirectory() / kEngineRootFileName;
            auto stream = IO::FileStream::Open(file, IO::OpenMode::kReadOnly);
            if (!stream)
            {
                Logger::LogError("Cannot read the engine root from '{}'; build the executable again to write it", file);
                return {};
            }

            festd::inline_string contents;
            contents.resize_uninitialized(static_cast<uint32_t>((*stream)->Length()));
            if ((*stream)->ReadToBuffer(contents.data(), contents.size()) != contents.size())
            {
                Logger::LogError("Cannot read the engine root from '{}'", file);
                return {};
            }

            uint32_t size = contents.size();
            while (size > 0 && IsLineBreak(contents.data()[size - 1]))
                --size;

            const IO::Path root = IO::GetAbsolutePath(festd::string_view{ contents.data(), size });
            if (!IO::Directory::Exists(root))
            {
                Logger::LogError("The engine root '{}' that '{}' names does not exist", root, file);
                return {};
            }

            return root;
        }
    } // namespace


    const IO::Path& GetEngineRoot()
    {
        static const IO::Path root = ReadEngineRoot();
        return root;
    }
#endif
} // namespace FE::Env
