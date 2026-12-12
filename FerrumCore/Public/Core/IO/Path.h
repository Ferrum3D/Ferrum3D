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


    struct PathView final
    {
        using Iter = FE::Internal::StrIterator;

        PathView() = default;

        explicit PathView(const char* data)
        {
            Parse(data);
        }

        explicit PathView(const festd::string_view view)
        {
            Parse(view);
        }

        explicit PathView(const Env::Name name)
        {
            Parse(festd::string_view(name));
        }

        [[nodiscard]] const char* data() const
        {
            return m_data;
        }

        [[nodiscard]] uint32_t size() const
        {
            return m_size;
        }

        [[nodiscard]] bool has_root_name() const
        {
            return m_rootNameSize > 0;
        }

        [[nodiscard]] bool has_root_directory() const
        {
            return m_hasRootDirectory;
        }

        [[nodiscard]] bool has_root_path() const
        {
            return m_hasRootDirectory || has_root_name();
        }

        [[nodiscard]] bool has_relative_path() const
        {
            return m_hasRelativePath;
        }

        [[nodiscard]] bool has_filename() const
        {
            return m_filenameSize > 0;
        }

        [[nodiscard]] bool has_stem() const
        {
            return m_filenameSize - m_extensionSize > 0;
        }

        [[nodiscard]] bool has_extension() const
        {
            return m_extensionSize > 0;
        }

        [[nodiscard]] bool is_absolute() const
        {
            return has_root_path();
        }

        [[nodiscard]] bool is_relative() const
        {
            return !has_root_path();
        }

        //! @brief The drive, e.g. "C:", or the server of a UNC path, e.g. "//server".
        [[nodiscard]] festd::string_view root_name() const
        {
            return festd::string_view{ m_data, m_rootNameSize };
        }

        //! @brief The separator after the root name, as written in the path.
        [[nodiscard]] festd::string_view root_directory() const
        {
            return m_hasRootDirectory ? festd::string_view{ m_data + m_rootNameSize, 1 } : festd::string_view{};
        }

        [[nodiscard]] festd::string_view root_path() const
        {
            return festd::string_view{ m_data, m_rootNameSize + (m_hasRootDirectory ? 1u : 0u) };
        }

        [[nodiscard]] festd::string_view parent_directory() const
        {
            return festd::string_view{ m_data, m_size - m_filenameSize - m_extensionSize };
        }

        [[nodiscard]] festd::string_view relative_path() const
        {
            if (!m_hasRelativePath)
                return festd::string_view{};

            const uint32_t rootSize = PathParser::GetRootSize(m_data, m_size);
            return festd::string_view{ m_data + rootSize, m_size - rootSize };
        }

        [[nodiscard]] festd::string_view filename() const
        {
            const uint32_t fullFilenameSize = m_filenameSize + m_extensionSize;
            return festd::string_view{ m_data + m_size - fullFilenameSize, fullFilenameSize };
        }

        [[nodiscard]] festd::string_view stem() const
        {
            const uint32_t fullFilenameSize = m_filenameSize + m_extensionSize;
            return festd::string_view{ m_data + m_size - fullFilenameSize, m_filenameSize };
        }

        [[nodiscard]] festd::string_view extension() const
        {
            return festd::string_view{ m_data + m_size - m_extensionSize, m_extensionSize };
        }

        [[nodiscard]] explicit operator festd::string_view() const
        {
            return festd::string_view{ m_data, m_size };
        }

        [[nodiscard]] Iter begin() const
        {
            return Iter{ m_data };
        }

        [[nodiscard]] Iter end() const
        {
            return Iter{ m_data + m_size };
        }

        std::strong_ordering operator<=>(const PathView& other) const
        {
            const festd::string_view lhs{ *this };
            const festd::string_view rhs{ other };
            return lhs <=> rhs;
        }

    private:
        void Parse(const festd::string_view view)
        {
            m_data = view.data();
            m_size = view.size();

            const char* afterRoot = PathParser::SkipPathRoot(m_data, m_size);
            const char* relativeStart = PathParser::SkipSeparators(afterRoot, m_size - static_cast<uint32_t>(afterRoot - m_data));
            m_rootNameSize = static_cast<uint32_t>(afterRoot - m_data);
            m_hasRootDirectory = relativeStart > afterRoot;
            m_hasRelativePath = m_data + m_size > relativeStart;

            const auto reverseLastSeparatorIter = eastl::find_if(view.rbegin(), view.rend(), [](const int32_t codepoint) {
                return PathParser::IsPathSeparator(codepoint);
            });

            const auto lastSeparatorIter = reverseLastSeparatorIter.base();

            auto dotIter = lastSeparatorIter;
            if (dotIter != view.end())
            {
                while (true)
                {
                    auto afterDot = dotIter;
                    ++afterDot;

                    const auto newDotIter = eastl::find_if(afterDot, view.end(), [](const int32_t codepoint) {
                        return codepoint == '.';
                    });

                    if (newDotIter == view.end())
                        break;

                    dotIter = newDotIter;
                }
            }

            if (dotIter == lastSeparatorIter)
            {
                m_extensionSize = 0;
                m_filenameSize = static_cast<uint32_t>(view.end().m_iter - dotIter.m_iter);
            }
            else
            {
                m_extensionSize = static_cast<uint32_t>(view.end().m_iter - dotIter.m_iter);
                m_filenameSize = static_cast<uint32_t>(dotIter.m_iter - lastSeparatorIter.m_iter);
            }
        }

        const char* m_data = nullptr;
        uint32_t m_size = 0;

        uint32_t m_filenameSize : 10;
        uint32_t m_extensionSize : 10;
        uint32_t m_rootNameSize : 10;
        uint32_t m_hasRootDirectory : 1;
        uint32_t m_hasRelativePath : 1;
    };


    //! @brief Represents a file system path.
    struct Path final : private Internal::PathBase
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

        using Base::data;
        using Base::empty;
        using Base::length;
        using Base::size;

        using Base::begin;
        using Base::end;

        Path() = default;

        Path(const char* str, const uint32_t size = 0)
            : Base(str, size ? size : ASCII::Length(str))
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
            return festd::string_view{ data(), size() };
        }

        //! @brief Append a path segment after a separator; an absolute segment replaces the path. append adds plain text.
        void append_path(festd::string_view path);

        Base& AsBaseString()
        {
            return *this;
        }

        const Base& AsBaseString() const
        {
            return *this;
        }
    };


    inline void Path::append_path(const festd::string_view path)
    {
        if (empty() || path.empty())
            return;

        if (PathParser::IsAbsolutePath(path.data(), path.size()))
        {
            assign(path.data(), path.size());
            return;
        }

        const char lastByte = data()[size() - 1];
        if (!PathParser::IsPathSeparator(lastByte))
            push_back('/');

        const char* appendData = PathParser::SkipSeparators(path.data(), path.size());
        const uint32_t skippedBytesCount = static_cast<uint32_t>(appendData - path.data());
        append(appendData, path.size() - skippedBytesCount);
    }


    inline Path& operator/=(Path& lhs, const festd::string_view rhs)
    {
        lhs.append_path(rhs);
        return lhs;
    }


    inline Path operator/(const Path& lhs, const festd::string_view rhs)
    {
        Path result = lhs;
        result /= rhs;
        return result;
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

        uint32_t end = PathParser::GetRootSize(data, size);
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
        const uint32_t rootSize = PathParser::GetRootSize(data, path.size());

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


    //! @brief Get absolute path given a relative one.
    Path GetAbsolutePath(festd::string_view path);


    //! @brief Collapse relative directories like '..', and replace all backslashes with forward slashes.
    Path NormalizePath(festd::string_view path);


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
    template<class TBuffer>
    struct ValueFormatter<TBuffer, IO::PathView>
    {
        void Format(TBuffer& buffer, const IO::PathView& value) const
        {
            buffer += festd::string_view(value.data(), value.size());
        }
    };


    template<class TBuffer>
    struct ValueFormatter<TBuffer, IO::Path>
    {
        void Format(TBuffer& buffer, const IO::Path& value) const
        {
            buffer += festd::string_view(value.data(), value.size());
        }
    };
} // namespace FE::Fmt
