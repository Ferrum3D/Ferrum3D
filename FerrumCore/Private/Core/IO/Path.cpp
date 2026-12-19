#include <Core/IO/Path.h>
#include <Core/IO/Platform/PlatformPath.h>

namespace FE::IO
{
    namespace
    {
        uint32_t TrimSeparators(const char* data, uint32_t size, const uint32_t minimum)
        {
            while (size > minimum && PathParser::IsPathSeparator(data[size - 1]))
                --size;

            return size;
        }


        uint32_t ComponentStart(const char* data, uint32_t size, const uint32_t minimum)
        {
            while (size > minimum && !PathParser::IsPathSeparator(data[size - 1]))
                --size;

            return size;
        }


        uint32_t ExtensionStart(const festd::string_view filename)
        {
            if (filename == "..")
                return filename.size();

            for (uint32_t end = filename.size(); end > 1; --end)
            {
                if (filename.data()[end - 1] == '.')
                    return end - 1;
            }

            return filename.size();
        }


        bool Aliases(const Path& path, const festd::string_view text)
        {
            const uintptr_t offset = reinterpret_cast<uintptr_t>(text.data()) - reinterpret_cast<uintptr_t>(path.data());
            return !text.empty() && offset < path.size();
        }


        void AppendComponent(Path& path, const festd::string_view component)
        {
            const bool bareDrive = path.size() == 2 && PathParser::HasWindowsDrivePrefix(path.data(), path.size());
            if (!bareDrive && !path.empty() && !PathParser::IsPathSeparator(path.data()[path.size() - 1]))
                path.push_back('/');

            path.append(component);
        }


        bool HasEqualPrefix(const PathView path, const PathView directory, const PathComparison comparison)
        {
            bool foldCase = comparison == PathComparison::kCaseInsensitiveASCII;
#if FE_PLATFORM_WINDOWS
            foldCase |= comparison == PathComparison::kPlatform;
#endif
            for (uint32_t index = 0; index < directory.size(); ++index)
            {
                const char lhs = path.data()[index];
                const char rhs = directory.data()[index];
                if (lhs == rhs || (PathParser::IsPathSeparator(lhs) && PathParser::IsPathSeparator(rhs)))
                    continue;

                if (!foldCase || ASCII::ToLower(lhs) != ASCII::ToLower(rhs))
                    return false;
            }

            return true;
        }


        PathView WithoutTrailingSeparators(const PathView path)
        {
            const uint32_t minimum = PathParser::GetAnchorSize(path.data(), path.size());
            return festd::string_view{ path.data(), TrimSeparators(path.data(), path.size(), minimum) };
        }


        bool MatchDirectory(PathView path, PathView directory, const PathComparison comparison, festd::string_view& suffix)
        {
            path = WithoutTrailingSeparators(path);
            directory = WithoutTrailingSeparators(directory);
            if (directory.empty() || path.size() < directory.size())
                return false;

            if (path.root_name().size() != directory.root_name().size() || path.is_absolute() != directory.is_absolute())
                return false;

            if (!HasEqualPrefix(path, directory, comparison))
                return false;

            const char* start = path.data() + directory.size();
            const uint32_t remaining = path.size() - directory.size();
            if (remaining != 0 && !PathParser::IsPathSeparator(start[-1]) && !PathParser::IsPathSeparator(*start))
                return false;

            start = PathParser::SkipSeparators(start, remaining);
            const festd::string_view relative{ start, path.data() + path.size() };
            for (const festd::string_view component : PathComponents{ relative })
            {
                if (component == "..")
                    return false;
            }

            suffix = relative;
            return true;
        }
    } // namespace


    festd::string_view GetRootName(const festd::string_view path)
    {
        return { path.data(), PathParser::SkipPathRoot(path.data(), path.size()) };
    }


    festd::string_view GetRootDirectory(const festd::string_view path)
    {
        const auto root = PathParser::ParseRoot(path.data(), path.size());
        if (root.m_nameEnd == root.m_end)
            return {};

        return { path.data() + root.m_nameEnd, 1 };
    }


    PathView GetRootPath(const festd::string_view path)
    {
        const auto root = PathParser::ParseRoot(path.data(), path.size());
        return festd::string_view{ path.data(), root.m_nameEnd + (root.m_end > root.m_nameEnd ? 1u : 0u) };
    }


    PathView GetRelativePath(const festd::string_view path)
    {
        const auto root = PathParser::ParseRoot(path.data(), path.size());
        return festd::string_view{ path.data() + root.m_end, path.size() - root.m_end };
    }


    PathView GetParentPath(const festd::string_view path)
    {
        const uint32_t anchor = PathParser::GetAnchorSize(path.data(), path.size());
        const uint32_t end = TrimSeparators(path.data(), path.size(), anchor);
        const uint32_t start = ComponentStart(path.data(), end, anchor);
        return festd::string_view{ path.data(), TrimSeparators(path.data(), start, anchor) };
    }


    festd::string_view GetFilename(const festd::string_view path)
    {
        const uint32_t start = ComponentStart(path.data(), path.size(), PathParser::ParseRoot(path.data(), path.size()).m_end);
        return { path.data() + start, path.size() - start };
    }


    festd::string_view GetStem(const festd::string_view path)
    {
        const auto name = GetFilename(path);
        return { name.data(), ExtensionStart(name) };
    }


    festd::string_view GetExtension(const festd::string_view path)
    {
        const auto name = GetFilename(path);
        const uint32_t start = ExtensionStart(name);
        return { name.data() + start, name.size() - start };
    }


    void Path::append_path(const festd::string_view path)
    {
        if (path.empty())
            return;

        if (empty() || PathParser::ParseRoot(path.data(), path.size()).m_end != 0)
        {
            assign(path);
            return;
        }

        if (Aliases(*this, path))
            AppendComponent(*this, Path{ path });
        else
            AppendComponent(*this, path);
    }


    void Path::remove_extension()
    {
        resize(size() - extension().size(), 0);
    }


    void Path::replace_extension(const festd::string_view replacement)
    {
        if (Aliases(*this, replacement))
        {
            replace_extension(Path{ replacement });
            return;
        }

        remove_extension();
        if (replacement.empty())
            return;

        if (replacement.data()[0] != '.')
            push_back('.');

        append(replacement);
    }


    void Path::remove_filename()
    {
        resize(size() - filename().size(), 0);
    }


    void Path::replace_filename(const festd::string_view replacement)
    {
        if (Aliases(*this, replacement))
        {
            replace_filename(Path{ replacement });
            return;
        }

        remove_filename();
        append_path(replacement);
    }


    void Path::remove_trailing_separators()
    {
        resize(WithoutTrailingSeparators(*this).size(), 0);
    }


    bool TryGetRelativePath(const PathView path, const PathView directory, festd::string_view& result,
                            const PathComparison comparison)
    {
        return MatchDirectory(path, directory, comparison, result) && !result.empty();
    }


    bool IsSamePath(PathView lhs, PathView rhs, const PathComparison comparison)
    {
        lhs = WithoutTrailingSeparators(lhs);
        rhs = WithoutTrailingSeparators(rhs);
        return lhs.size() == rhs.size() && HasEqualPrefix(lhs, rhs, comparison);
    }


    bool IsDescendantOf(const PathView path, const PathView directory, const PathComparison comparison)
    {
        festd::string_view suffix;
        return TryGetRelativePath(path, directory, suffix, comparison);
    }


    bool IsSameOrDescendantOf(const PathView path, const PathView directory, const PathComparison comparison)
    {
        festd::string_view suffix;
        return MatchDirectory(path, directory, comparison, suffix);
    }


    Path ResolvePath(const festd::string_view base, const festd::string_view path)
    {
        const PathView child{ path };
        if (child.is_absolute())
            return NormalizePath(path);

        if (child.has_root_name())
        {
            const PathView parent{ base };
            if (parent.root_name().empty() || ASCII::ToLower(base.data()[0]) != ASCII::ToLower(path.data()[0]))
                return {};

            return NormalizePath(Path{ base } / child.relative_path());
        }

        return NormalizePath(Path{ base } / path);
    }


    Path GetAbsolutePath(const festd::string_view path)
    {
        if (IsAbsolutePath(path))
            return NormalizePath(path);

        return ResolvePath(Directory::GetCurrentDirectory(), path);
    }


    Path NormalizePath(const festd::string_view path)
    {
        const auto root = PathParser::ParseRoot(path.data(), path.size());
        Path result;
        result.reserve(path.size());
        if (root.m_isUNC)
        {
            result.append("//");
            result.append(path.data() + 2, root.m_nameEnd - 2);
        }
        else if (root.m_nameEnd != 0)
        {
            result.append(path.data(), root.m_nameEnd);
        }

        if (root.m_end > root.m_nameEnd)
            result.push_back('/');

        // Keep the root, UNC share and any unresolved leading parents below the pop boundary.
        uint32_t anchor = result.size();
        bool needsShare = root.m_isUNC;
        for (const festd::string_view component : PathView{ path }.components())
        {
            if (component == ".")
                continue;

            if (component == "..")
            {
                if (result.size() > anchor)
                {
                    const uint32_t start = ComponentStart(result.data(), result.size(), anchor);
                    result.resize(TrimSeparators(result.data(), start, anchor), 0);
                }
                else if (!root.IsAbsolute())
                {
                    AppendComponent(result, component);
                    anchor = result.size();
                }

                continue;
            }

            AppendComponent(result, component);
            if (needsShare)
            {
                anchor = result.size();
                needsShare = false;
            }
        }

        return result;
    }


    Path MakeNativePath(const festd::string_view path)
    {
        Path result{ path };
#if FE_PLATFORM_WINDOWS
        char* bytes = result.data();
        for (uint32_t index = 0; index < result.size(); ++index)
        {
            if (bytes[index] == '/')
                bytes[index] = '\\';
        }
#endif

        return result;
    }


    Path Directory::GetCurrentDirectory()
    {
        return Platform::GetCurrentDirectory();
    }


    void Directory::SetCurrentDirectory(const festd::string_view path)
    {
        Platform::SetCurrentDirectory(path);
    }


    Path Directory::GetExecutableDirectory()
    {
        const Path executablePath = Platform::GetExecutablePath();
        return executablePath.parent_path();
    }
} // namespace FE::IO
