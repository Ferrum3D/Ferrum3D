#include <Core/Time/DateTime.h>
#include <cstring>
#include <itoa/jeaiii_to_text.h>

namespace FE::Fmt
{
    namespace
    {
        constexpr festd::string_view kDayNames[] = {
            "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday",
        };


        constexpr festd::string_view kMonthNames[] = {
            "January", "February", "March",     "April",   "May",      "June",
            "July",    "August",   "September", "October", "November", "December",
        };


        constexpr const char* kDateTimeSpecifiers = "aAbBdDeFhHIMmnpRSTtuwyY%";
        constexpr const char* kTimeSpanSpecifiers = "HjMnQqRSTt%";

        constexpr uint64_t kSecondsPerDay = 24 * 60 * 60;


        bool IsSpecifier(const char* it, const char* end, const char* specifiers)
        {
            if (it == end || *it == '\0')
                return false;

            return strchr(specifiers, *it) != nullptr;
        }


        //! @brief Parse `[[fill]align][width]` followed by a pattern of literal text and `%` conversion specifiers.
        const char* ParseTimePattern(ParseContext& ctx, FormatSpec& spec, festd::string_view& pattern, const char* specifiers)
        {
            const char* it = ParsePaddingSpec(ctx, spec);
            if (ctx.HasError())
                return it;

            const char* begin = it;
            const char* end = ctx.end();
            for (; it != end && *it != '}'; ++it)
            {
                if (*it == '{')
                {
                    ctx.ReportError("Invalid format string: '{' can't be used in a time pattern");
                    return it;
                }

                if (*it != '%')
                    continue;

                ++it;
                if (!IsSpecifier(it, end, specifiers))
                {
                    ctx.ReportError("Invalid format string: unsupported time conversion specifier");
                    return it;
                }
            }

            pattern = festd::string_view{ begin, static_cast<uint32_t>(it - begin) };
            return it;
        }


        //! @brief Write literal text of a validated pattern and call `writeField(output, specifier)` for its specifiers.
        template<class TWriteField>
        void WritePattern(OutputBuffer& output, const festd::string_view pattern, const TWriteField& writeField)
        {
            const char* literal = pattern.data();
            const char* end = pattern.data() + pattern.size();
            for (const char* it = literal; it != end; ++it)
            {
                if (*it != '%')
                    continue;

                output.Append(literal, static_cast<uint32_t>(it - literal));
                ++it;
                writeField(output, *it);
                literal = it + 1;
            }

            output.Append(literal, static_cast<uint32_t>(end - literal));
        }


        void WriteNumber(OutputBuffer& output, const uint64_t value, const uint32_t minDigits, const char pad = '0')
        {
            char digits[20];
            const auto size = static_cast<uint32_t>(jeaiii::to_text_from_integer(digits, value) - digits);
            if (size < minDigits)
                output.Append(minDigits - size, pad);

            output.Append(digits, size);
        }


        void WriteNumber(OutputBuffer& output, const int32_t value, const uint32_t minDigits, const char pad = '0')
        {
            if (value < 0)
                output.Append('-');

            WriteNumber(output, static_cast<uint64_t>(value < 0 ? -int64_t{ value } : int64_t{ value }), minDigits, pad);
        }


        template<uint32_t TSize>
        festd::string_view GetName(const festd::string_view (&names)[TSize], const int32_t index)
        {
            const bool isValid = index >= 0 && static_cast<uint32_t>(index) < TSize;
            FE_AssertDebug(isValid, "Date component is out of range");
            return isValid ? names[index] : "?";
        }


        festd::string_view Abbreviate(const festd::string_view name)
        {
            return festd::string_view{ name.data(), Math::Min(name.size(), 3u) };
        }


        void WriteDateTimeField(OutputBuffer& output, const char specifier, const FE::Internal::DateTimeBase& value)
        {
            const auto writeComposite = [&value](OutputBuffer& compositeOutput, const festd::string_view pattern) {
                WritePattern(compositeOutput, pattern, [&value](OutputBuffer& fieldOutput, const char fieldSpecifier) {
                    WriteDateTimeField(fieldOutput, fieldSpecifier, value);
                });
            };

            const int32_t hour = value.Hour();
            switch (specifier)
            {
            case 'Y':
                WriteNumber(output, value.Year(), 4);
                break;

            case 'y':
                WriteNumber(output, (value.Year() % 100 + 100) % 100, 2);
                break;

            case 'm':
                WriteNumber(output, value.Month() + 1, 2);
                break;

            case 'B':
                output.Append(GetName(kMonthNames, value.Month()));
                break;

            case 'b':
            case 'h':
                output.Append(Abbreviate(GetName(kMonthNames, value.Month())));
                break;

            case 'd':
                WriteNumber(output, value.Day(), 2);
                break;

            case 'e':
                WriteNumber(output, value.Day(), 2, ' ');
                break;

            case 'A':
                output.Append(GetName(kDayNames, value.DayOfWeek()));
                break;

            case 'a':
                output.Append(Abbreviate(GetName(kDayNames, value.DayOfWeek())));
                break;

            case 'u':
                WriteNumber(output, value.DayOfWeek() == 0 ? 7 : value.DayOfWeek(), 1);
                break;

            case 'w':
                WriteNumber(output, value.DayOfWeek(), 1);
                break;

            case 'H':
                WriteNumber(output, hour, 2);
                break;

            case 'I':
                WriteNumber(output, hour % 12 == 0 ? 12 : hour % 12, 2);
                break;

            case 'p':
                output.Append(hour < 12 ? "AM" : "PM");
                break;

            case 'M':
                WriteNumber(output, value.Minute(), 2);
                break;

            case 'S':
                WriteNumber(output, value.Second(), 2);
                break;

            case 'F':
                writeComposite(output, "%Y-%m-%d");
                break;

            case 'D':
                writeComposite(output, "%m/%d/%y");
                break;

            case 'T':
                writeComposite(output, "%H:%M:%S");
                break;

            case 'R':
                writeComposite(output, "%H:%M");
                break;

            case 'n':
                output.Append('\n');
                break;

            case 't':
                output.Append('\t');
                break;

            default:
                output.Append('%');
                break;
            }
        }


        enum class TimeUnit : uint8_t
        {
            kSeconds,
            kMinutes,
            kHours,
            kDays,
        };


        TimeUnit GetSpecifierUnit(const char specifier)
        {
            switch (specifier)
            {
            case 'j':
                return TimeUnit::kDays;

            case 'H':
            case 'T':
            case 'R':
                return TimeUnit::kHours;

            case 'M':
                return TimeUnit::kMinutes;

            default:
                return TimeUnit::kSeconds;
            }
        }


        TimeUnit GetLargestUnit(const festd::string_view pattern)
        {
            const char* data = pattern.data();
            TimeUnit largestUnit = TimeUnit::kSeconds;
            for (uint32_t index = 0; index + 1 < pattern.size(); ++index)
            {
                if (data[index] != '%')
                    continue;

                ++index;
                const TimeUnit unit = GetSpecifierUnit(data[index]);
                if (unit > largestUnit)
                    largestUnit = unit;
            }

            return largestUnit;
        }


        struct TimeSpanParts final
        {
            uint64_t m_totalSeconds = 0;
            uint64_t m_days = 0;
            uint64_t m_hours = 0;
            uint64_t m_minutes = 0;
            uint64_t m_seconds = 0;
        };


        //! @brief Split a time span so that the largest unit holds the rest of the span and smaller ones wrap around.
        TimeSpanParts SplitTimeSpan(const uint64_t totalSeconds, const TimeUnit largestUnit)
        {
            TimeSpanParts parts;
            parts.m_totalSeconds = totalSeconds;
            parts.m_days = totalSeconds / kSecondsPerDay;
            parts.m_hours = totalSeconds / (60 * 60);
            parts.m_minutes = totalSeconds / 60;
            parts.m_seconds = totalSeconds;

            if (largestUnit > TimeUnit::kHours)
                parts.m_hours %= 24;

            if (largestUnit > TimeUnit::kMinutes)
                parts.m_minutes %= 60;

            if (largestUnit > TimeUnit::kSeconds)
                parts.m_seconds %= 60;

            return parts;
        }


        void WriteTimeSpanField(OutputBuffer& output, const char specifier, const TimeSpanParts& parts)
        {
            const auto writeComposite = [&parts](OutputBuffer& compositeOutput, const festd::string_view pattern) {
                WritePattern(compositeOutput, pattern, [&parts](OutputBuffer& fieldOutput, const char fieldSpecifier) {
                    WriteTimeSpanField(fieldOutput, fieldSpecifier, parts);
                });
            };

            switch (specifier)
            {
            case 'j':
                WriteNumber(output, parts.m_days, 1);
                break;

            case 'H':
                WriteNumber(output, parts.m_hours, 2);
                break;

            case 'M':
                WriteNumber(output, parts.m_minutes, 2);
                break;

            case 'S':
                WriteNumber(output, parts.m_seconds, 2);
                break;

            case 'T':
                writeComposite(output, "%H:%M:%S");
                break;

            case 'R':
                writeComposite(output, "%H:%M");
                break;

            case 'Q':
                WriteNumber(output, parts.m_totalSeconds, 1);
                break;

            case 'q':
                output.Append('s');
                break;

            case 'n':
                output.Append('\n');
                break;

            case 't':
                output.Append('\t');
                break;

            default:
                output.Append('%');
                break;
            }
        }
    } // namespace


    const char* Internal::DateTimeFormatterBase::ParsePattern(ParseContext& ctx, const festd::string_view defaultPattern)
    {
        const char* it = ParseTimePattern(ctx, m_spec, m_pattern, kDateTimeSpecifiers);
        if (m_pattern.empty())
            m_pattern = defaultPattern;

        return it;
    }


    void Internal::DateTimeFormatterBase::Format(const FE::Internal::DateTimeBase& value, FormatContext& ctx) const
    {
        const festd::string_view pattern = m_pattern;
        WritePaddedWith(ctx.Out(), ctx.Resolve(m_spec), Align::kLeft, [pattern, &value](OutputBuffer& output) {
            WritePattern(output, pattern, [&value](OutputBuffer& fieldOutput, const char specifier) {
                WriteDateTimeField(fieldOutput, specifier, value);
            });
        });
    }


    const char* ValueFormatter<TimeSpan>::Parse(ParseContext& ctx)
    {
        return ParseTimePattern(ctx, m_spec, m_pattern, kTimeSpanSpecifiers);
    }


    void ValueFormatter<TimeSpan>::Format(const TimeSpan& value, FormatContext& ctx) const
    {
        const TimeValue seconds = value.TotalSeconds();
        const bool isNegative = seconds < 0;
        const uint64_t totalSeconds = isNegative ? 0 - static_cast<uint64_t>(seconds) : static_cast<uint64_t>(seconds);

        festd::string_view pattern = m_pattern;
        if (pattern.empty())
            pattern = totalSeconds >= kSecondsPerDay ? "%j.%T" : "%T";

        const TimeSpanParts parts = SplitTimeSpan(totalSeconds, GetLargestUnit(pattern));
        WritePaddedWith(ctx.Out(), ctx.Resolve(m_spec), Align::kLeft, [pattern, isNegative, &parts](OutputBuffer& output) {
            if (isNegative)
                output.Append('-');

            WritePattern(output, pattern, [&parts](OutputBuffer& fieldOutput, const char specifier) {
                WriteTimeSpanField(fieldOutput, specifier, parts);
            });
        });
    }
} // namespace FE::Fmt
