#pragma once
#include <Core/Strings/Format.h>
#include <Core/Time/TimeSpan.h>

namespace FE
{
    namespace TZ
    {
        struct Convert;
    }


    namespace Internal
    {
        class DateTimeBase
        {
        protected:
            SystemTimeInfo m_data{};

            DateTimeBase() = default;

            explicit DateTimeBase(const SystemTimeInfo data)
                : m_data(data)
            {
            }

        public:
            [[nodiscard]] int32_t Year() const
            {
                return m_data.m_year + 1900;
            }

            [[nodiscard]] int32_t Month() const
            {
                return m_data.m_month;
            }

            [[nodiscard]] int32_t Day() const
            {
                return m_data.m_day;
            }

            [[nodiscard]] int32_t DayOfWeek() const
            {
                return m_data.m_dayOfWeek;
            }

            [[nodiscard]] int32_t Hour() const
            {
                return m_data.m_hour;
            }

            [[nodiscard]] int32_t Minute() const
            {
                return m_data.m_minute;
            }

            [[nodiscard]] int32_t Second() const
            {
                return m_data.m_second;
            }
        };
    } // namespace Internal


    //! @brief A struct that represents date and time, template parameter specifies the time zone.
    //!
    //! @see TZ::UTC, TZ::Local
    template<class TTimeZone>
    class DateTime final : public Internal::DateTimeBase
    {
        //! @cond
        friend TZ::Convert;
        //! @endcond

        explicit DateTime(const SystemTimeInfo data)
            : DateTimeBase(data)
        {
        }

    public:
        DateTime() = default;

        //! @brief Get the current date and time.
        [[nodiscard]] static DateTime Now()
        {
            return FromUnixTime(Platform::GetCurrentTimeUTC());
        }

        //! @brief Get the number of seconds since the Unix epoch.
        [[nodiscard]] TimeValue ToUnixTime() const
        {
            return TTimeZone::ToUnixTime(m_data);
        }

        //! @brief Create the object from the number of seconds since the Unix epoch.
        [[nodiscard]] static DateTime FromUnixTime(TimeValue time)
        {
            return DateTime{ TTimeZone::FromUnixTime(time) };
        }
    };


    template<class TTimeZone1, class TTimeZone2>
    [[nodiscard]] TimeSpan operator-(DateTime<TTimeZone1> lhs, DateTime<TTimeZone2> rhs)
    {
        if constexpr (std::is_same_v<TTimeZone1, TTimeZone2>)
        {
            // Avoid conversion when we know the time zones are the same.
            const auto a = std::bit_cast<SystemTimeInfo>(lhs);
            const auto b = std::bit_cast<SystemTimeInfo>(rhs);
            return TimeSpan::FromSeconds(Platform::ConstructTime(a) - Platform::ConstructTime(b));
        }

        return TimeSpan::FromSeconds(lhs.ToUnixTime() - rhs.ToUnixTime());
    }


    template<class TTimeZone1, class TTimeZone2>
    [[nodiscard]] bool operator==(DateTime<TTimeZone1> lhs, DateTime<TTimeZone2> rhs)
    {
        if constexpr (std::is_same_v<TTimeZone1, TTimeZone2>)
        {
            return std::bit_cast<uint64_t>(lhs) == std::bit_cast<uint64_t>(rhs);
        }
        else
        {
            return lhs.ToUnixTime() == rhs.ToUnixTime();
        }
    }


    template<class TTimeZone1, class TTimeZone2>
    [[nodiscard]] bool operator!=(DateTime<TTimeZone1> lhs, DateTime<TTimeZone2> rhs)
    {
        return !(lhs == rhs);
    }


    namespace TZ
    {
        //! @brief Coordinated universal time. Use it to store and compare time.
        struct UTC final
        {
            UTC() = delete;

            //! @brief Convert the date and time to Unix time.
            [[nodiscard]] static TimeValue ToUnixTime(const SystemTimeInfo dateTime)
            {
                return Platform::ConstructTime(dateTime);
            }

            //! @brief Convert Unix time to the date and time.
            [[nodiscard]] static SystemTimeInfo FromUnixTime(const TimeValue time)
            {
                return Platform::DeconstructTime(time);
            }
        };


        //! @brief The time zone of the current machine. Use it to display time.
        struct Local final
        {
            Local() = delete;

            //! @brief Convert the local date and time to Unix time.
            [[nodiscard]] static TimeValue ToUnixTime(const SystemTimeInfo dateTime)
            {
                SystemTimeInfo utc;
                FE_Verify(Platform::ConvertLocalTimeToUTC(dateTime, utc));
                return Platform::ConstructTime(utc);
            }

            //! @brief Convert Unix time to the local date and time.
            [[nodiscard]] static SystemTimeInfo FromUnixTime(const TimeValue time)
            {
                SystemTimeInfo local;
                FE_Verify(Platform::ConvertUTCToLocalTime(Platform::DeconstructTime(time), local));
                return local;
            }
        };


        //! @brief Converts time between time zones.
        struct Convert final
        {
            Convert() = delete;

            //! @brief Convert the date and time to another time zone, e.g. `TZ::Convert::To<TZ::Local>(time)`.
            template<class TDestTimeZone, class TSourceTimeZone>
            [[nodiscard]] static DateTime<TDestTimeZone> To(DateTime<TSourceTimeZone> dateTime)
            {
                if constexpr (std::is_same_v<TDestTimeZone, TSourceTimeZone>)
                    return dateTime;
                else
                    return DateTime<TDestTimeZone>::FromUnixTime(dateTime.ToUnixTime());
            }
        };
    } // namespace TZ
} // namespace FE


namespace FE::Fmt
{
    namespace Internal
    {
        struct DateTimeFormatterBase
        {
            void Format(const FE::Internal::DateTimeBase& value, FormatContext& ctx) const;

        protected:
            const char* ParsePattern(ParseContext& ctx, festd::string_view defaultPattern);

        private:
            FormatSpec m_spec;
            festd::string_view m_pattern;
        };
    } // namespace Internal


    //! @brief Formats date and time with a pattern of `%` conversion specifiers after the optional `[[fill]align][width]`.
    //!
    //! The default pattern is ISO 8601: `%FT%TZ` for UTC and `%FT%T` for local time.
    //!
    //! Specifiers:
    //! - `%Y` year, at least 4 digits; `%y` last 2 digits of the year;
    //! - `%m` month `01-12`; `%B` month name; `%b` and `%h` abbreviated month name;
    //! - `%d` day of month `01-31`; `%e` day of month padded with a space;
    //! - `%A` weekday name; `%a` abbreviated weekday name; `%u` weekday `1-7` from Monday; `%w` weekday `0-6` from Sunday;
    //! - `%H` hour `00-23`; `%I` hour `01-12`; `%p` `AM` or `PM`; `%M` minute; `%S` second;
    //! - `%F` = `%Y-%m-%d`; `%D` = `%m/%d/%y`; `%T` = `%H:%M:%S`; `%R` = `%H:%M`;
    //! - `%n` newline; `%t` tab; `%%` percent sign.
    template<class TTimeZone>
    struct ValueFormatter<DateTime<TTimeZone>> : public Internal::DateTimeFormatterBase
    {
        const char* Parse(ParseContext& ctx)
        {
            // Local time has no zone designator, its offset from UTC is unknown.
            return ParsePattern(ctx, std::is_same_v<TTimeZone, TZ::UTC> ? "%FT%TZ" : "%FT%T");
        }
    };
} // namespace FE::Fmt
