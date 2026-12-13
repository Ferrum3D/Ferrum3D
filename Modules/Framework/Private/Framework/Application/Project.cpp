#include <Framework/Application/Project.h>

#include <Core/CLI/CommandLine.h>
#include <Core/IO/FileStream.h>
#include <Core/IO/MemoryStream.h>
#include <Core/Serialization/JsonSerialization.h>
#include <Core/Strings/Format.h>

namespace FE::Framework
{
    namespace
    {
        [[nodiscard]] festd::fixed_string DescribeLoadError(const Serialization::Error& error)
        {
            switch (error.m_code)
            {
            case Serialization::ResultCode::kJsonParseError:
                return Fmt::FixedFormat("invalid JSON at line {}, column {}", error.m_line, error.m_column);
            case Serialization::ResultCode::kTypeMismatch:
            case Serialization::ResultCode::kMalformedData:
                return "not a project file";
            default:
                return Fmt::FixedFormat("cannot read the project ({})", festd::to_underlying(error.m_code));
            }
        }


        [[nodiscard]] festd::expected<Project, festd::fixed_string> ReadProject(IO::IStream& stream)
        {
            Project project;
            Serialization::JsonFormat format;
            Serialization::DeserializationContext context(&stream, format);
            if (context.Load(project) != Serialization::ResultCode::kSuccess)
                return festd::unexpected(DescribeLoadError(context.GetError()));

            if (project.m_name.empty())
                return festd::unexpected(festd::fixed_string{ "the project has no name" });

            if (project.m_assetDirectory.empty())
                return festd::unexpected(festd::fixed_string{ "the project has no asset directory" });

            return project;
        }
    } // namespace


    festd::expected<Project, festd::fixed_string> LoadProject(const IO::Path& path)
    {
        auto file = IO::FileStream::Open(path, IO::OpenMode::kReadOnly);
        if (!file)
            return festd::unexpected(festd::fixed_string{ IO::GetResultDesc(file.error()) });

        return ReadProject(*file->Get());
    }


    festd::expected<Project, festd::fixed_string> ParseProject(const festd::span<const std::byte> contents)
    {
        IO::ReadOnlyMemoryStream stream{ contents };
        return ReadProject(stream);
    }


    festd::expected<Project, festd::fixed_string> LoadProjectArgument(const int32_t argc, const char** argv, IO::Path& path)
    {
        festd::inline_vector<festd::string_view, 16> args;
        for (int32_t index = 1; index < argc; ++index)
            args.push_back(argv[index]);

        const festd::optional<festd::string_view> argument = Cli::GetValue(festd::span{ args.data(), args.size() }, "--project");
        if (!argument || argument->empty())
            return festd::unexpected(festd::fixed_string{ "Option '--project' is required" });

        path = IO::NormalizePath(IO::GetAbsolutePath(*argument));
        auto project = LoadProject(path);
        if (!project)
            return festd::unexpected(Fmt::FixedFormat("{}: {}", path, festd::string_view{ project.error() }));

        return project;
    }


    bool SaveProject(const IO::Path& path, const Project& project)
    {
        return IO::WriteFileAtomically(path, [&project](IO::FileStream& stream) {
            Serialization::JsonFormat format;
            Serialization::SerializationContext context(&stream, format);
            return context.Store(project) == Serialization::ResultCode::kSuccess;
        });
    }


    IO::Path ResolveProjectPath(const IO::Path& projectPath, const IO::Path& path)
    {
        if (IO::PathView{ path }.is_absolute())
            return IO::NormalizePath(path);

        return IO::NormalizePath(IO::PathView{ projectPath }.parent_directory() / path);
    }
} // namespace FE::Framework
