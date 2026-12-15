#pragma once
#include <festd/Internal/StringBase.h>

namespace FE::PathParser
{
    //! @brief Return whether the codepoint is a forward slash or a backslash.
    [[nodiscard]] FE_FORCE_INLINE constexpr bool IsPathSeparator(const int32_t codepoint)
    {
        return codepoint == '/' || codepoint == '\\';
    }


    //! @brief Check for a drive letter followed by a colon, including drive-relative paths such as "C:File".
    [[nodiscard]] FE_FORCE_INLINE constexpr bool HasWindowsDrivePrefix(const char* str, const uint32_t length)
    {
        return length >= 2 && ASCII::IsLetter(str[0]) && str[1] == ':';
    }


    //! @brief Check for two leading separators followed by the first non-separator byte of a UNC server name.
    [[nodiscard]] FE_FORCE_INLINE constexpr bool HasWindowsUNCPrefix(const char* str, const uint32_t length)
    {
        return length >= 3 && IsPathSeparator(str[0]) && IsPathSeparator(str[1]) && !IsPathSeparator(str[2]);
    }


    //! @brief Return the pointer just past the drive or UNC server name, or str if neither is present.
    //! Separators following the name are left for SkipSeparators.
    [[nodiscard]] constexpr const char* SkipPathRoot(const char* str, const uint32_t length)
    {
        if (length < 2)
            return str;

        if (HasWindowsDrivePrefix(str, length))
            return str + 2;

        if (HasWindowsUNCPrefix(str, length))
        {
            const char* prefixEnd = str + 2;
            while (prefixEnd < str + length && !IsPathSeparator(*prefixEnd))
                ++prefixEnd;

            return prefixEnd;
        }

        return str;
    }


    //! @brief Return the first non-separator in the byte range, or the end of the range.
    [[nodiscard]] constexpr const char* SkipSeparators(const char* str, const uint32_t length)
    {
        const char* end = str + length;
        while (str < end && IsPathSeparator(*str))
            ++str;

        return str;
    }


    //! @brief Return the first separator in the byte range, or the end of the range.
    [[nodiscard]] constexpr const char* SkipUntilSeparator(const char* str, const uint32_t length)
    {
        const char* end = str + length;
        while (str < end && !IsPathSeparator(*str))
            ++str;

        return str;
    }


    //! @brief Root boundaries measured in bytes from the start of the original UTF-8 path.
    struct Root
    {
        uint32_t m_nameEnd; //!< Offset after the drive or UNC server name, or zero for an unnamed root.
        uint32_t m_end;     //!< Offset after the root name and all following separators.
        bool m_isUNC;       //!< Whether the root name identifies a UNC server.

        //! @brief Return true for UNC paths and paths with a root directory, including "/Foo" and "C:/Foo".
        [[nodiscard]] bool IsAbsolute() const
        {
            return m_isUNC || m_end > m_nameEnd;
        }
    };


    //! @brief Locate the root name and directory in a byte range without consuming the first relative component.
    [[nodiscard]] inline Root ParseRoot(const char* data, const uint32_t size)
    {
        const char* nameEnd = SkipPathRoot(data, size);
        const uint32_t nameSize = static_cast<uint32_t>(nameEnd - data);
        const char* end = SkipSeparators(nameEnd, size - nameSize);
        return { nameSize, static_cast<uint32_t>(end - data), HasWindowsUNCPrefix(data, size) };
    }


    //! @brief Return the length in bytes of the prefix preserved when walking up the path.
    //! This includes the UNC share for "//server/share/File", the drive and one separator for "C:/File",
    //! and just the drive for "C:File". A path without a root has an anchor size of zero.
    [[nodiscard]] inline uint32_t GetAnchorSize(const char* data, const uint32_t size)
    {
        const Root root = ParseRoot(data, size);
        if (!root.m_isUNC)
            return root.m_nameEnd + (root.m_end > root.m_nameEnd ? 1u : 0u);

        return static_cast<uint32_t>(SkipUntilSeparator(data + root.m_end, size - root.m_end) - data);
    }
} // namespace FE::PathParser
