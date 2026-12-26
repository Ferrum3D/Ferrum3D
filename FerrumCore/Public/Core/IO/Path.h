#pragma once
#include <Core/IO/PathParser.h>
#include <Core/Strings/Format.h>
#include <festd/fixed_function.h>
#include <festd/string.h>

namespace FE::IO
{
    namespace Internal
    {
        using PathBase = FE::Internal::StringImpl<FE::Internal::BasicStringImpl<FE::Internal::DefaultInlineStringStorage<126>>>;
    }


    struct Path;
    struct PathView;


    //! Iterates the nonempty components after the root name and separators, including "." and "..".
    struct PathComponents final
    {
        //! @brief Iterates over the components of a path.
        struct Iterator
        {
            const char* m_begin;
            const char* m_end;
            const char* m_limit;

            [[nodiscard]] festd::string_view operator*() const
            {
                return { m_begin, m_end };
            }

            Iterator& operator++()
            {
                m_begin = PathParser::SkipSeparators(m_end, static_cast<uint32_t>(m_limit - m_end));
                m_end = PathParser::SkipUntilSeparator(m_begin, static_cast<uint32_t>(m_limit - m_begin));
                return *this;
            }

            bool operator==(const Iterator&) const = default;
        };

        festd::string_view m_relative;

        //! @brief Get the iterator to the first component.
        [[nodiscard]] Iterator begin() const
        {
            const char* data = m_relative.data();
            return { data, PathParser::SkipUntilSeparator(data, m_relative.size()), data + m_relative.size() };
        }

        //! @brief Get the iterator to the end of the path.
        [[nodiscard]] Iterator end() const
        {
            const char* limit = m_relative.data() + m_relative.size();
            return { limit, limit, limit };
        }
    };


    //! @brief Check if a path is absolute.
    [[nodiscard]] inline bool IsAbsolutePath(const festd::string_view path)
    {
        return PathParser::ParseRoot(path.data(), path.size()).IsAbsolute();
    }


    //! @brief Get the drive or the server name, e.g. `C:` or `//server`. Empty if there is none.
    [[nodiscard]] festd::string_view GetRootName(festd::string_view path);

    //! @brief Get the separator that follows the root name. Empty if there is none.
    [[nodiscard]] festd::string_view GetRootDirectory(festd::string_view path);

    //! @brief Get the root name together with the root directory, e.g. `C:/`.
    [[nodiscard]] PathView GetRootPath(festd::string_view path);

    //! @brief Get the part of a path that follows its root path.
    [[nodiscard]] PathView GetRelativePath(festd::string_view path);

    //! @brief Get the path of the directory that contains the file or directory.
    [[nodiscard]] PathView GetParentPath(festd::string_view path);

    //! @brief Get the part of a path that follows the last separator.
    [[nodiscard]] festd::string_view GetFilename(festd::string_view path);

    //! @brief Get the file name without the extension.
    [[nodiscard]] festd::string_view GetStem(festd::string_view path);

    //! @brief Get the extension of the file name including the dot.
    //!
    //! Names that start with their only dot, e.g. `.gitignore`, do not have an extension.
    [[nodiscard]] festd::string_view GetExtension(festd::string_view path);


    namespace Internal
    {
        template<class T>
        struct PathQueries
        {
            [[nodiscard]] bool is_absolute() const
            {
                return IsAbsolutePath(Text());
            }

            [[nodiscard]] bool is_relative() const
            {
                return !is_absolute();
            }

            [[nodiscard]] bool has_root_name() const
            {
                return !root_name().empty();
            }

            [[nodiscard]] bool has_root_directory() const
            {
                return !root_directory().empty();
            }

            [[nodiscard]] bool has_root_path() const
            {
                return !root_path().empty();
            }

            [[nodiscard]] bool has_relative_path() const
            {
                return !relative_path().empty();
            }

            [[nodiscard]] bool has_filename() const
            {
                return !filename().empty();
            }

            [[nodiscard]] bool has_stem() const
            {
                return !stem().empty();
            }

            [[nodiscard]] bool has_extension() const
            {
                return !extension().empty();
            }

            [[nodiscard]] festd::string_view root_name() const
            {
                return GetRootName(Text());
            }

            [[nodiscard]] festd::string_view root_directory() const
            {
                return GetRootDirectory(Text());
            }

            [[nodiscard]] PathView root_path() const;
            [[nodiscard]] PathView relative_path() const;

            //! Ignore trailing separators and remove the last component. Roots are their own parent.
            [[nodiscard]] PathView parent_path() const;

            [[nodiscard]] festd::string_view filename() const
            {
                return GetFilename(Text());
            }

            [[nodiscard]] festd::string_view stem() const
            {
                return GetStem(Text());
            }

            [[nodiscard]] festd::string_view extension() const
            {
                return GetExtension(Text());
            }

            [[nodiscard]] PathComponents components() const
            {
                return { GetRelativePath(Text()) };
            }

        private:
            [[nodiscard]] festd::string_view Text() const
            {
                return static_cast<const T&>(*this).view();
            }
        };
    } // namespace Internal


    //! Borrowed UTF-8 path. Queries return slices valid until the backing string changes.
    struct PathView final : public Internal::PathQueries<PathView>
    {
        using Iter = FE::Internal::StrIterator;

        PathView() = default;

        PathView(const char* data)
            : m_view(data)
        {
        }

        PathView(const festd::string_view view)
            : m_view(view)
        {
        }

        PathView(const Path& path);
        PathView(Path&&) = delete;

        explicit PathView(const Env::Name name)
            : m_view(name)
        {
        }

        //! @brief Get the path as a string view.
        [[nodiscard]] festd::string_view view() const
        {
            return m_view;
        }

        operator festd::string_view() const
        {
            return m_view;
        }

        //! @brief Get the pointer to the first character. The string is not necessarily null-terminated.
        [[nodiscard]] const char* data() const
        {
            return m_view.data();
        }

        //! @brief Get the length of the path in bytes.
        [[nodiscard]] uint32_t size() const
        {
            return m_view.size();
        }

        //! @brief Check if the path is empty.
        [[nodiscard]] bool empty() const
        {
            return m_view.empty();
        }

        //! @brief Get the iterator to the first codepoint.
        [[nodiscard]] Iter begin() const
        {
            return m_view.begin();
        }

        //! @brief Get the iterator to the end of the string.
        [[nodiscard]] Iter end() const
        {
            return m_view.end();
        }

        bool operator==(const festd::string_view other) const
        {
            return m_view == other;
        }

        std::strong_ordering operator<=>(const festd::string_view other) const
        {
            return m_view <=> other;
        }

    private:
        festd::string_view m_view;
    };


    template<class T>
    inline PathView Internal::PathQueries<T>::root_path() const
    {
        return GetRootPath(Text());
    }


    template<class T>
    inline PathView Internal::PathQueries<T>::relative_path() const
    {
        return GetRelativePath(Text());
    }


    template<class T>
    inline PathView Internal::PathQueries<T>::parent_path() const
    {
        return GetParentPath(Text());
    }


    //! @brief Represents a file system path.
    struct Path final
        : private Internal::PathBase
        , public Internal::PathQueries<Path>
    {
        using Iter = FE::Internal::StrIterator;

        using value_type = char;

        using Base = Internal::PathBase;

        using Base::clear;
        using Base::reserve;
        using Base::resize;
        using Base::Base::assign;

        using Base::push_back;
        using Base::Base::append;

        using Base::byte_at;
        using Base::codepoint_at;

        using Base::find_first_of;
        using Base::find_last_of;

        using Base::c_str;
        using Base::data;
        using Base::empty;
        using Base::length;
        using Base::size;

        using Base::begin;
        using Base::end;

        Path() = default;

        Path(const char* str)
            : Base(str, ASCII::Length(str))
        {
        }

        Path(const char* str, const uint32_t size)
            : Base(str, size)
        {
        }

        Path(const festd::string_view view)
            : Base(view.data(), view.size())
        {
        }

        Path(const PathView view)
            : Base(view.data(), view.size())
        {
        }

        using Base::operator Env::Name;

        operator festd::string_view() const
        {
            return view();
        }

        //! @brief Get the path as a string view.
        [[nodiscard]] festd::string_view view() const
        {
            return { data(), size() };
        }

        //! @brief Remove the extension including the dot.
        void remove_extension();

        //! @brief Replace the extension or add one if there is none.
        //!
        //! @param extension The new extension with or without the dot. An empty string removes the extension.
        void replace_extension(festd::string_view extension);

        //! @brief Remove everything after the last separator.
        void remove_filename();

        //! @brief Replace the part that follows the last separator.
        void replace_filename(festd::string_view filename);

        //! @brief Remove separators from the end of the path, except for the root directory.
        void remove_trailing_separators();

        //! Append a path segment after a separator. A root name or leading separator replaces the path.
        void append_path(festd::string_view path);

        //! @brief Get the path as a string, e.g. to pass it to functions that write to strings.
        Base& AsBaseString()
        {
            return *this;
        }

        const Base& AsBaseString() const
        {
            return *this;
        }
    };


    inline PathView::PathView(const Path& path)
        : m_view(path.view())
    {
    }


    inline Path& operator/=(Path& lhs, const festd::string_view rhs)
    {
        lhs.append_path(rhs);
        return lhs;
    }


    inline Path operator/(Path lhs, const festd::string_view rhs)
    {
        lhs /= rhs;
        return lhs;
    }


    //! @brief Visit the root of the path and then each of its directories down to the path itself, e.g. "C:/", "C:/Foo" and
    //! "C:/Foo/Bar".
    //!
    //! Visited paths keep the separators inside them but not trailing ones, except the root's. Traversal stops when the
    //! function returns false.
    template<class TFunc>
    void TraversePath(const festd::string_view path, const TFunc& func)
    {
        const char* data = path.data();
        const uint32_t size = path.size();

        uint32_t end = PathParser::GetAnchorSize(data, size);
        if (end > 0 && !func(festd::string_view{ data, end }))
            return;

        while (end < size)
        {
            const char* componentStart = PathParser::SkipSeparators(data + end, size - end);
            const char* componentEnd =
                PathParser::SkipUntilSeparator(componentStart, size - static_cast<uint32_t>(componentStart - data));
            if (componentEnd == componentStart)
                return;

            end = static_cast<uint32_t>(componentEnd - data);
            if (!func(festd::string_view{ data, end }))
                return;
        }
    }


    //! @brief Visit the path and then each of its parent directories up to the root, e.g. "C:/Foo/Bar", "C:/Foo" and "C:/".
    //!
    //! Visited paths keep the separators inside them but not trailing ones, except the root's. Traversal stops when the
    //! function returns false.
    template<class TFunc>
    void TraversePathUpwards(const festd::string_view path, const TFunc& func)
    {
        const char* data = path.data();
        const uint32_t rootSize = PathParser::GetAnchorSize(data, path.size());

        uint32_t size = path.size();
        while (size > 0)
        {
            while (size > rootSize && PathParser::IsPathSeparator(data[size - 1]))
                --size;

            if (!func(festd::string_view{ data, size }) || size <= rootSize)
                return;

            while (size > rootSize && !PathParser::IsPathSeparator(data[size - 1]))
                --size;
        }
    }


    //! @brief Specifies how characters of paths are compared.
    enum class PathComparison : uint8_t
    {
        kExact,                //!< Case-sensitive.
        kCaseInsensitiveASCII, //!< Ignores the case of ASCII letters.
        kPlatform,             //!< The rules of the current platform.
    };


    //! Lexical comparisons on normalized paths. Both separator spellings are equivalent.
    //! Platform comparison folds ASCII case on Windows. No filesystem links are resolved.
    [[nodiscard]] bool IsSamePath(PathView lhs, PathView rhs, PathComparison comparison = PathComparison::kPlatform);

    //! @brief Check if a path is inside of a directory. Returns false for the directory itself.
    [[nodiscard]] bool IsDescendantOf(PathView path, PathView directory, PathComparison comparison = PathComparison::kPlatform);

    //! @brief Check if a path is a directory or something inside of it.
    [[nodiscard]] bool IsSameOrDescendantOf(PathView path, PathView directory,
                                            PathComparison comparison = PathComparison::kPlatform);

    //! Return the suffix of a strict descendant, borrowed from path.
    [[nodiscard]] bool TryGetRelativePath(PathView path, PathView directory, festd::string_view& result,
                                          PathComparison comparison = PathComparison::kPlatform);

    //! A drive-relative path requires a base on the same drive. Otherwise resolution returns an empty path.
    [[nodiscard]] Path ResolvePath(festd::string_view base, festd::string_view path);

    //! @brief Resolve against the working directory and normalize. A different drive without a root directory returns empty.
    Path GetAbsolutePath(festd::string_view path);


    //! @brief Collapse relative directories like '..', and replace all backslashes with forward slashes.
    Path NormalizePath(festd::string_view path);


    //! @brief Replace separators with the preferred separator of the platform: backslashes on Windows, unchanged elsewhere.
    //!
    //! Engine paths use forward slashes; use this only for operating system APIs that require native separators.
    Path MakeNativePath(festd::string_view path);


    namespace Directory
    {
        //! @brief Get the current working directory for the current process.
        Path GetCurrentDirectory();

        //! @brief Change the current working directory for the current process.
        void SetCurrentDirectory(festd::string_view path);

        //! @brief Get the directory where the executable image of the current process is located.
        Path GetExecutableDirectory();
    } // namespace Directory
} // namespace FE::IO


namespace FE::Fmt
{
    template<>
    struct ValueFormatter<IO::PathView> : public ValueFormatter<festd::string_view>
    {
        void Format(const IO::PathView& value, FormatContext& ctx) const
        {
            ValueFormatter<festd::string_view>::Format(festd::string_view(value.data(), value.size()), ctx);
        }
    };


    template<>
    struct ValueFormatter<IO::Path> : public ValueFormatter<festd::string_view>
    {
        void Format(const IO::Path& value, FormatContext& ctx) const
        {
            ValueFormatter<festd::string_view>::Format(festd::string_view(value.data(), value.size()), ctx);
        }
    };
} // namespace FE::Fmt
