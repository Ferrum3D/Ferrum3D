#pragma once
#include <Core/Base/PlatformInclude.h>
#include <Core/IO/BaseIO.h>
#include <Core/Time/BaseTime.h>
#include <festd/vector.h>

namespace FE::Platform
{
    struct WideString
    {
        festd::pmr::inline_vector<WCHAR, MAX_PATH> m_value;

        WideString(const festd::string_view str, std::pmr::memory_resource* allocator = nullptr)
            : m_value(allocator ? allocator : std::pmr::get_default_resource())
        {
            const int32_t length = MultiByteToWideChar(CP_UTF8, 0, str.data(), str.size(), nullptr, 0);
            if (length < 0)
                return;

            m_value.resize(length + 1, 0);
            MultiByteToWideChar(CP_UTF8, 0, str.data(), str.size(), m_value.data(), m_value.size());
        }

        [[nodiscard]] WCHAR* data()
        {
            return m_value.data();
        }

        [[nodiscard]] const WCHAR* data() const
        {
            return m_value.data();
        }

        [[nodiscard]] uint32_t size() const
        {
            return m_value.size();
        }
    };


    template<class TString>
    TString ConvertWideString(const festd::span<const WCHAR> str)
    {
        TString result;

        const int32_t length = WideCharToMultiByte(CP_UTF8, 0, str.data(), str.size(), nullptr, 0, nullptr, nullptr);
        if (length < 0)
            return result;

        result.resize(length, 0);
        WideCharToMultiByte(CP_UTF8, 0, str.data(), str.size(), result.data(), result.size(), nullptr, nullptr);
        return result;
    }


    template<class TString>
    TString ConvertWideString(const WCHAR* str, size_t length = Constants::kMaxValue<size_t>)
    {
        if (length == Constants::kMaxValue<size_t>)
            length = wcslen(str);

        return ConvertWideString<TString>(festd::span(str, static_cast<uint32_t>(length)));
    }


    inline constexpr int64_t kWindowsTicksPerSecond = 10000000;
    inline constexpr int64_t kWindowsUnixEpochDifference = 11644473600;


    inline TimeValue ConvertWindowsTickToUnixSeconds(const int64_t windowsTicks)
    {
        return windowsTicks / kWindowsTicksPerSecond - kWindowsUnixEpochDifference;
    }


    inline TimeValue ConvertFiletimeToUnixSeconds(const FILETIME fileTime)
    {
        LARGE_INTEGER ftInt;
        ftInt.HighPart = fileTime.dwHighDateTime;
        ftInt.LowPart = fileTime.dwLowDateTime;
        return ConvertWindowsTickToUnixSeconds(ftInt.QuadPart);
    }


    template<class TTimeZone>
    DateTime<TTimeZone> ConvertFiletimeToDateTime(const FILETIME fileTime)
    {
        const TimeValue unixTime = ConvertFiletimeToUnixSeconds(fileTime);
        const DateTime utc = DateTime<TZ::UTC>::FromUnixTime(unixTime);
        return TZ::Convert::To<TTimeZone>(utc);
    }


    inline void ConvertDateTimeToSystemTime(const SystemTimeInfo dateTime, SYSTEMTIME& result)
    {
        result.wYear = static_cast<WORD>(dateTime.m_year + 1900);
        result.wMonth = static_cast<WORD>(dateTime.m_month) + 1;
        result.wDay = static_cast<WORD>(dateTime.m_day);
        result.wDayOfWeek = static_cast<WORD>(dateTime.m_dayOfWeek);
        result.wHour = static_cast<WORD>(dateTime.m_hour);
        result.wMinute = static_cast<WORD>(dateTime.m_minute);
        result.wSecond = static_cast<WORD>(dateTime.m_second);
        result.wMilliseconds = 0;
    }


    inline void ConvertSystemTimeToDateTime(const SYSTEMTIME& systemTime, SystemTimeInfo& result)
    {
        result.m_year = systemTime.wYear - 1900;
        result.m_month = systemTime.wMonth - 1;
        result.m_day = systemTime.wDay;
        result.m_dayOfWeek = systemTime.wDayOfWeek;
        result.m_hour = systemTime.wHour;
        result.m_minute = systemTime.wMinute;
        result.m_second = systemTime.wSecond;
    }


    inline IO::FileAttributeFlags ConvertFileAttributeFlags(const DWORD attributes)
    {
        if (attributes == INVALID_FILE_ATTRIBUTES)
            return IO::FileAttributeFlags::kInvalid;

        IO::FileAttributeFlags result = IO::FileAttributeFlags::kNone;
        if (attributes & FILE_ATTRIBUTE_HIDDEN)
            result |= IO::FileAttributeFlags::kHidden;
        if (attributes & FILE_ATTRIBUTE_DIRECTORY)
            result |= IO::FileAttributeFlags::kDirectory;
        if (attributes & FILE_ATTRIBUTE_READONLY)
            result |= IO::FileAttributeFlags::kReadOnly;

        return result;
    }


    inline IO::ResultCode ConvertWin32IOError(const DWORD error)
    {
        switch (error)
        {
        case ERROR_ALREADY_EXISTS:
        case ERROR_FILE_EXISTS:
            return IO::ResultCode::kFileExists;
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
            return IO::ResultCode::kNoFileOrDirectory;
        case ERROR_ACCESS_DENIED:
            return IO::ResultCode::kPermissionDenied;
        case ERROR_SHARING_VIOLATION:
        case ERROR_INVALID_PARAMETER:
            return IO::ResultCode::kInvalidArgument;
        case ERROR_FILE_TOO_LARGE:
            return IO::ResultCode::kFileTooLarge;
        case ERROR_TOO_MANY_OPEN_FILES:
            return IO::ResultCode::kTooManyOpenFiles;
        case ERROR_SEEK:
            return IO::ResultCode::kInvalidSeek;
        case ERROR_NOT_SUPPORTED:
            return IO::ResultCode::kNotSupported;
        case ERROR_PIPE_BUSY:
            return IO::ResultCode::kBusy;
        case ERROR_BROKEN_PIPE:
        case ERROR_NO_DATA:
        case ERROR_PIPE_NOT_CONNECTED:
            return IO::ResultCode::kBrokenPipe;
        case ERROR_OPERATION_ABORTED:
            return IO::ResultCode::kCanceled;
        case ERROR_SEM_TIMEOUT:
            return IO::ResultCode::kTimedOut;
        default:
            return IO::ResultCode::kUnknownError;
        }
    }
} // namespace FE::Platform
