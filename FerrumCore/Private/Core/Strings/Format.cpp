#include <Core/Strings/Format.h>
#include <charconv>
#include <cmath>
#include <cstring>
#include <itoa/jeaiii_to_text.h>
#include <limits>

FE_PUSH_MSVC_WARNING(4702)
#include <dragonbox/dragonbox.h>
FE_POP_MSVC_WARNING()

namespace FE::Fmt
{
    namespace
    {
        constexpr char kLowerDigits[] = "0123456789abcdef";
        constexpr char kUpperDigits[] = "0123456789ABCDEF";

        constexpr uint32_t kMaxSpecNumber = INT32_MAX;
        constexpr uint32_t kMaxFloatPrecision = 1 << 20;
        constexpr uint32_t kFloatStackBufferSize = 512;
        constexpr uint32_t kShortestFloatBufferSize = 32;


        //! @brief Counts the codepoints written to it and discards the text.
        struct MeasuringOutputBuffer final : public OutputBuffer
        {
            MeasuringOutputBuffer()
                : OutputBuffer(m_storage, sizeof(m_storage), &Grow)
            {
            }

            [[nodiscard]] uint32_t Finish()
            {
                Grow(*this, 0);
                return m_width;
            }

        private:
            static void Grow(OutputBuffer& buffer, uint32_t)
            {
                auto& self = static_cast<MeasuringOutputBuffer&>(buffer);

                // Continuation bytes aren't counted, so a codepoint split between two flushes is counted once.
                self.m_width += UTF8::CountCodepoints(self.m_data, self.m_size);
                self.m_size = 0;
            }

            uint32_t m_width = 0;
            char m_storage[64];
        };


        struct Padding final
        {
            uint32_t m_left = 0;
            uint32_t m_right = 0;
        };


        Padding CalculatePadding(const FormatSpec& spec, const uint32_t width, const Align defaultAlign)
        {
            if (spec.m_width <= width)
                return {};

            const uint32_t padding = spec.m_width - width;
            const Align align = spec.m_align == Align::kDefault ? defaultAlign : spec.m_align;
            switch (align)
            {
            case Align::kRight:
                return { padding, 0 };
            case Align::kCenter:
                return { padding / 2, padding - padding / 2 };
            default:
                return { 0, padding };
            }
        }


        void WriteFill(OutputBuffer& output, const FormatSpec& spec, const uint32_t count)
        {
            if (spec.m_fillSize == 1)
            {
                output.Append(count, spec.m_fill[0]);
                return;
            }

            for (uint32_t index = 0; index < count; ++index)
                output.Append(spec.m_fill, spec.m_fillSize);
        }


        void WritePaddedText(OutputBuffer& output, const char* data, const uint32_t size, const uint32_t width,
                             const FormatSpec& spec, const Align defaultAlign)
        {
            const Padding padding = CalculatePadding(spec, width, defaultAlign);
            WriteFill(output, spec, padding.m_left);
            output.Append(data, size);
            WriteFill(output, spec, padding.m_right);
        }


        //! @brief Write a number as a prefix (sign and base) followed by digits.
        //!
        //! Zero padding goes between the prefix and the digits, it is ignored when the specification has an alignment.
        void WriteNumber(OutputBuffer& output, const char* prefix, const uint32_t prefixSize, const char* digits,
                         const uint32_t digitCount, const FormatSpec& spec)
        {
            const uint32_t width = prefixSize + digitCount;
            if (spec.m_zeroPad && spec.m_align == Align::kDefault)
            {
                output.Append(prefix, prefixSize);
                if (spec.m_width > width)
                    output.Append(spec.m_width - width, '0');

                output.Append(digits, digitCount);
                return;
            }

            const Padding padding = CalculatePadding(spec, width, Align::kRight);
            WriteFill(output, spec, padding.m_left);
            output.Append(prefix, prefixSize);
            output.Append(digits, digitCount);
            WriteFill(output, spec, padding.m_right);
        }


        uint32_t WriteSign(char* prefix, const bool isNegative, const Sign sign)
        {
            if (isNegative)
            {
                prefix[0] = '-';
                return 1;
            }

            switch (sign)
            {
            case Sign::kPlus:
                prefix[0] = '+';
                return 1;
            case Sign::kSpace:
                prefix[0] = ' ';
                return 1;
            default:
                return 0;
            }
        }


        uint32_t WriteBasePrefix(char* prefix, const char type, const uint64_t value)
        {
            switch (type)
            {
            case 'x':
            case 'X':
            case 'b':
            case 'B':
                prefix[0] = '0';
                prefix[1] = type;
                return 2;
            case 'o':
                if (value == 0)
                    return 0;

                prefix[0] = '0';
                return 1;
            default:
                return 0;
            }
        }


        struct Digits final
        {
            const char* m_data = nullptr;
            uint32_t m_size = 0;
        };


        Digits WritePow2Digits(char (&buffer)[64], uint64_t value, const uint32_t bitsPerDigit, const char* digitTable)
        {
            const uint64_t mask = (UINT64_C(1) << bitsPerDigit) - 1;
            char* end = buffer + sizeof(buffer);
            char* output = end;
            do
            {
                *--output = digitTable[value & mask];
                value >>= bitsPerDigit;
            }
            while (value != 0);

            return { output, static_cast<uint32_t>(end - output) };
        }


        Digits WriteDigits(char (&buffer)[64], const uint64_t value, const char type)
        {
            switch (type)
            {
            case 'x':
                return WritePow2Digits(buffer, value, 4, kLowerDigits);
            case 'X':
                return WritePow2Digits(buffer, value, 4, kUpperDigits);
            case 'b':
            case 'B':
                return WritePow2Digits(buffer, value, 1, kLowerDigits);
            case 'o':
                return WritePow2Digits(buffer, value, 3, kLowerDigits);
            default:
                return { buffer, static_cast<uint32_t>(jeaiii::to_text_from_integer(buffer, value) - buffer) };
            }
        }


        void WriteCodepoint(OutputBuffer& output, const uint64_t absValue, const bool isNegative, const FormatSpec& spec)
        {
            // Encoding a zero would embed a null terminator in the output.
            const int32_t codepoint = !isNegative && absValue <= 0x10ffff ? static_cast<int32_t>(absValue) : -1;
            const bool isValid = codepoint != 0 && UTF8::IsValidCodepoint(codepoint);
            FE_Assert(isValid, "Integer is not a valid non-zero Unicode codepoint");

            char bytes[4] = { '\xef', '\xbf', '\xbd' };
            int32_t size = 3;
            if (isValid)
                size = UTF8::Encode(codepoint, bytes);

            WritePaddedText(output, bytes, static_cast<uint32_t>(size), 1, spec, Align::kLeft);
        }


        void WriteInteger(OutputBuffer& output, const uint64_t absValue, const bool isNegative, const FormatSpec& spec)
        {
            if (spec.m_type == 'c')
            {
                WriteCodepoint(output, absValue, isNegative, spec);
                return;
            }

            char prefix[3];
            uint32_t prefixSize = WriteSign(prefix, isNegative, spec.m_sign);
            if (spec.m_alternate)
                prefixSize += WriteBasePrefix(prefix + prefixSize, spec.m_type, absValue);

            char buffer[64];
            const Digits digits = WriteDigits(buffer, absValue, spec.m_type);
            WriteNumber(output, prefix, prefixSize, digits.m_data, digits.m_size, spec);
        }


        void WriteSigned(OutputBuffer& output, const int64_t value, const FormatSpec& spec)
        {
            const bool isNegative = value < 0;
            const uint64_t absValue = isNegative ? 0 - static_cast<uint64_t>(value) : static_cast<uint64_t>(value);
            WriteInteger(output, absValue, isNegative, spec);
        }


        bool IsTextPresentation(const char type)
        {
            return type == '\0' || type == 'c' || type == 's' || type == '?';
        }


        //! @brief Reject the numeric flags for presentation types that write text, e.g. integers formatted as characters.
        void ValidateTextPresentation(ParseContext& ctx, const FormatSpec& spec)
        {
            const bool hasNumericFlags = spec.m_sign != Sign::kMinus || spec.m_alternate || spec.m_zeroPad;
            if (hasNumericFlags)
                ctx.ReportError("Sign, '#' and '0' are not allowed with a text presentation type");
        }


        struct EscapeWriter final
        {
            void Write(const char* data, const uint32_t size, const uint32_t width)
            {
                if (m_isTruncated || width > m_maxWidth - m_width)
                {
                    m_isTruncated = true;
                    return;
                }

                if (m_output)
                    m_output->Append(data, size);

                m_width += width;
            }

            OutputBuffer* m_output = nullptr;
            uint32_t m_maxWidth = Constants::kMaxU32;
            uint32_t m_width = 0;
            bool m_isTruncated = false;
        };


        void WriteHexEscape(EscapeWriter& writer, const char kind, const uint32_t value)
        {
            char digitBuffer[64];
            const Digits digits = WritePow2Digits(digitBuffer, value, 4, kLowerDigits);

            char buffer[16] = { '\\', kind, '{' };
            memcpy(buffer + 3, digits.m_data, digits.m_size);
            buffer[3 + digits.m_size] = '}';

            const uint32_t size = digits.m_size + 4;
            writer.Write(buffer, size, size);
        }


        void WriteEscapedAscii(EscapeWriter& writer, const char c, const char quote)
        {
            switch (c)
            {
            case '\t':
                writer.Write("\\t", 2, 2);
                return;
            case '\n':
                writer.Write("\\n", 2, 2);
                return;
            case '\r':
                writer.Write("\\r", 2, 2);
                return;
            case '\\':
                writer.Write("\\\\", 2, 2);
                return;
            default:
                break;
            }

            const auto byte = static_cast<uint8_t>(c);
            if (c == quote)
            {
                const char escaped[] = { '\\', c };
                writer.Write(escaped, 2, 2);
            }
            else if (byte < 0x20 || byte == 0x7f)
            {
                WriteHexEscape(writer, 'u', byte);
            }
            else if (byte >= 0x80)
            {
                WriteHexEscape(writer, 'x', byte);
            }
            else
            {
                writer.Write(&c, 1, 1);
            }
        }


        void WriteEscaped(EscapeWriter& writer, const char* data, const uint32_t size, const char quote)
        {
            writer.Write(&quote, 1, 1);

            uint32_t index = 0;
            while (index < size)
            {
                if (static_cast<uint8_t>(data[index]) >= 0x80)
                {
                    int32_t codepoint;
                    const int32_t bytesRead = UTF8::DecodeForward(data + index, static_cast<int32_t>(size - index), &codepoint);
                    if (bytesRead > 0)
                    {
                        writer.Write(data + index, static_cast<uint32_t>(bytesRead), 1);
                        index += static_cast<uint32_t>(bytesRead);
                        continue;
                    }
                }

                // ASCII and the bytes of invalid sequences.
                WriteEscapedAscii(writer, data[index], quote);
                ++index;
            }

            writer.Write(&quote, 1, 1);
        }


        //! @brief Write a quoted string or character with escape sequences, as the `?` presentation type does.
        void WriteEscapedPadded(OutputBuffer& output, const char* data, const uint32_t size, const char quote,
                                const FormatSpec& spec)
        {
            const uint32_t maxWidth = spec.HasPrecision() ? spec.m_precision : Constants::kMaxU32;

            EscapeWriter measure{ nullptr, maxWidth };
            if (spec.m_width > 0)
                WriteEscaped(measure, data, size, quote);

            const Padding padding = CalculatePadding(spec, measure.m_width, Align::kLeft);
            WriteFill(output, spec, padding.m_left);

            EscapeWriter writer{ &output, maxWidth };
            WriteEscaped(writer, data, size, quote);
            WriteFill(output, spec, padding.m_right);
        }


        int32_t GetFixedSize(const int32_t digitCount, const int32_t exponent)
        {
            if (exponent >= 0)
                return digitCount + exponent;

            if (digitCount + exponent > 0)
                return digitCount + 1;

            return 2 - exponent;
        }


        int32_t GetScientificSize(const int32_t digitCount, const int32_t exponent)
        {
            const int32_t scientificExponent = exponent + digitCount - 1;
            const int32_t exponentDigitCount = Math::Abs(scientificExponent) >= 100 ? 3 : 2;
            const int32_t pointSize = digitCount > 1 ? 1 : 0;
            return digitCount + pointSize + 2 + exponentDigitCount;
        }


        uint32_t WriteFixedDigits(char* buffer, const char* digits, const int32_t digitCount, const int32_t exponent)
        {
            char* output = buffer;
            if (exponent >= 0)
            {
                memcpy(output, digits, digitCount);
                output += digitCount;
                memset(output, '0', exponent);
                output += exponent;
            }
            else if (digitCount + exponent > 0)
            {
                const int32_t integerSize = digitCount + exponent;
                memcpy(output, digits, integerSize);
                output += integerSize;
                *output++ = '.';
                memcpy(output, digits + integerSize, -exponent);
                output += -exponent;
            }
            else
            {
                const int32_t zeroCount = -(digitCount + exponent);
                *output++ = '0';
                *output++ = '.';
                memset(output, '0', zeroCount);
                output += zeroCount;
                memcpy(output, digits, digitCount);
                output += digitCount;
            }

            return static_cast<uint32_t>(output - buffer);
        }


        uint32_t WriteScientificDigits(char* buffer, const char* digits, const int32_t digitCount, const int32_t exponent)
        {
            char* output = buffer;
            *output++ = digits[0];
            if (digitCount > 1)
            {
                *output++ = '.';
                memcpy(output, digits + 1, digitCount - 1);
                output += digitCount - 1;
            }

            const int32_t scientificExponent = exponent + digitCount - 1;
            *output++ = 'e';
            *output++ = scientificExponent < 0 ? '-' : '+';

            uint32_t absExponent = static_cast<uint32_t>(Math::Abs(scientificExponent));
            if (absExponent >= 100)
            {
                *output++ = static_cast<char>('0' + absExponent / 100);
                absExponent %= 100;
            }

            *output++ = static_cast<char>('0' + absExponent / 10);
            *output++ = static_cast<char>('0' + absExponent % 10);
            return static_cast<uint32_t>(output - buffer);
        }


        //! @brief Write the shortest round-trip representation of a finite non-negative number.
        //!
        //! Chooses between fixed and scientific notation like `std::to_chars` without a format: the shorter one wins and
        //! fixed notation wins a tie.
        template<class T>
        uint32_t WriteShortestDigits(const T value, char* buffer)
        {
            if (value == 0)
            {
                buffer[0] = '0';
                return 1;
            }

            const auto decimal = jkj::dragonbox::to_decimal(value,
                                                            jkj::dragonbox::policy::sign::ignore,
                                                            jkj::dragonbox::policy::trailing_zero::remove);

            char digits[24];
            const auto digitCount = static_cast<int32_t>(jeaiii::to_text_from_integer(digits, decimal.significand) - digits);
            const int32_t exponent = decimal.exponent;

            if (GetFixedSize(digitCount, exponent) <= GetScientificSize(digitCount, exponent))
                return WriteFixedDigits(buffer, digits, digitCount, exponent);

            return WriteScientificDigits(buffer, digits, digitCount, exponent);
        }


        //! @brief Make sure that a number has a decimal point, as the alternate form requires.
        //!
        //! The buffer must have room for one more character.
        uint32_t InsertDecimalPoint(char* buffer, const uint32_t size)
        {
            uint32_t exponentPosition = size;
            for (uint32_t index = 0; index < size; ++index)
            {
                if (buffer[index] == '.')
                    return size;

                if (buffer[index] == 'e' || buffer[index] == 'p')
                {
                    exponentPosition = index;
                    break;
                }
            }

            memmove(buffer + exponentPosition + 1, buffer + exponentPosition, size - exponentPosition);
            buffer[exponentPosition] = '.';
            return size + 1;
        }


        int32_t ParseExponent(const char* begin, const char* end)
        {
            const char* it = end;
            while (it != begin && *(it - 1) != 'e')
                --it;

            const bool isNegative = it != end && *it == '-';
            if (it != end && (*it == '-' || *it == '+'))
                ++it;

            int32_t exponent = 0;
            for (; it != end; ++it)
                exponent = exponent * 10 + (*it - '0');

            return isNegative ? -exponent : exponent;
        }


        //! @brief Format like `printf("%#.*g")`: general notation that keeps trailing zeros.
        template<class T>
        std::to_chars_result WriteAlternateGeneral(char* buffer, char* end, const T value, const int32_t precision)
        {
            const int32_t significantDigits = precision == 0 ? 1 : precision;
            const std::to_chars_result scientific =
                std::to_chars(buffer, end, value, std::chars_format::scientific, significantDigits - 1);
            if (scientific.ec != std::errc{})
                return scientific;

            const int32_t exponent = ParseExponent(buffer, scientific.ptr);
            if (exponent < -4 || exponent >= significantDigits)
                return scientific;

            return std::to_chars(buffer, end, value, std::chars_format::fixed, significantDigits - 1 - exponent);
        }


        template<class T>
        std::to_chars_result WritePreciseDigits(char* buffer, char* end, const T value, const FormatSpec& spec,
                                                const int32_t precision)
        {
            const int32_t defaultPrecision = precision < 0 ? 6 : precision;
            switch (spec.m_type)
            {
            case 'a':
            case 'A':
                if (precision < 0)
                    return std::to_chars(buffer, end, value, std::chars_format::hex);

                return std::to_chars(buffer, end, value, std::chars_format::hex, precision);
            case 'e':
            case 'E':
                return std::to_chars(buffer, end, value, std::chars_format::scientific, defaultPrecision);
            case 'f':
            case 'F':
                return std::to_chars(buffer, end, value, std::chars_format::fixed, defaultPrecision);
            case 'g':
            case 'G':
                if (spec.m_alternate)
                    return WriteAlternateGeneral(buffer, end, value, defaultPrecision);

                return std::to_chars(buffer, end, value, std::chars_format::general, defaultPrecision);
            default:
                return std::to_chars(buffer, end, value, std::chars_format::general, precision);
            }
        }


        template<class T>
        uint32_t GetPreciseBufferSize(const FormatSpec& spec, const uint32_t precision)
        {
            constexpr uint32_t kMaxIntegerDigits = std::numeric_limits<T>::max_exponent10 + 1;
            const bool isFixed = spec.m_type == 'f' || spec.m_type == 'F' || spec.m_type == 'g' || spec.m_type == 'G';
            return precision + (isFixed ? kMaxIntegerDigits + precision : precision) + 32;
        }


        const char* GetNonFiniteText(const bool isNan, const bool isUpper)
        {
            if (isNan)
                return isUpper ? "NAN" : "nan";

            return isUpper ? "INF" : "inf";
        }


        template<class T>
        void WriteFloat(OutputBuffer& output, const T value, const FormatSpec& spec)
        {
            const T absValue = std::fabs(value);

            char prefix[1];
            const uint32_t prefixSize = WriteSign(prefix, std::signbit(value), spec.m_sign);
            const bool isUpper = ASCII::IsUpper(spec.m_type);

            if (!std::isfinite(value))
            {
                const char* text = GetNonFiniteText(std::isnan(value), isUpper);

                // Zero padding doesn't apply to infinity and NaN.
                FormatSpec textSpec = spec;
                textSpec.m_zeroPad = false;
                WriteNumber(output, prefix, prefixSize, text, 3, textSpec);
                return;
            }

            if (spec.m_type == '\0' && !spec.HasPrecision())
            {
                char buffer[kShortestFloatBufferSize + 1];
                uint32_t size = WriteShortestDigits(absValue, buffer);
                if (spec.m_alternate)
                    size = InsertDecimalPoint(buffer, size);

                WriteNumber(output, prefix, prefixSize, buffer, size, spec);
                return;
            }

            const uint32_t precision = spec.HasPrecision() ? Math::Min(spec.m_precision, kMaxFloatPrecision) : 6;
            const uint32_t bufferSize = GetPreciseBufferSize<T>(spec, precision);

            char stackBuffer[kFloatStackBufferSize];
            festd::string heapBuffer;
            char* buffer = stackBuffer;
            if (bufferSize > kFloatStackBufferSize)
            {
                heapBuffer.resize_uninitialized(bufferSize);
                buffer = heapBuffer.data();
            }

            // Leave room for a decimal point inserted by the alternate form.
            const int32_t precisionArg = spec.HasPrecision() ? static_cast<int32_t>(precision) : -1;
            const std::to_chars_result result = WritePreciseDigits(buffer, buffer + bufferSize - 1, absValue, spec, precisionArg);
            FE_Assert(result.ec == std::errc{}, "Floating-point formatting buffer is too small");
            if (result.ec != std::errc{})
                return;

            uint32_t size = static_cast<uint32_t>(result.ptr - buffer);
            if (spec.m_alternate)
                size = InsertDecimalPoint(buffer, size);

            if (isUpper)
            {
                for (uint32_t index = 0; index < size; ++index)
                    buffer[index] = ASCII::ToUpper(buffer[index]);
            }

            WriteNumber(output, prefix, prefixSize, buffer, size, spec);
        }


        bool TryParseAlign(const char c, Align& align)
        {
            switch (c)
            {
            case '<':
                align = Align::kLeft;
                return true;
            case '>':
                align = Align::kRight;
                return true;
            case '^':
                align = Align::kCenter;
                return true;
            default:
                return false;
            }
        }


        bool TryParseSign(const char c, Sign& sign)
        {
            switch (c)
            {
            case '-':
                sign = Sign::kMinus;
                return true;
            case '+':
                sign = Sign::kPlus;
                return true;
            case ' ':
                sign = Sign::kSpace;
                return true;
            default:
                return false;
            }
        }


        //! @brief Parse a non-empty sequence of decimal digits.
        const char* ParseNumber(ParseContext& ctx, const char* it, const char* end, uint32_t& value)
        {
            uint64_t result = 0;
            for (; it != end && ASCII::IsDigit(*it); ++it)
            {
                result = result * 10 + static_cast<uint32_t>(*it - '0');
                if (result > kMaxSpecNumber)
                {
                    ctx.ReportError("Invalid format string: number is too big");
                    return it;
                }
            }

            value = static_cast<uint32_t>(result);
            return it;
        }


        //! @brief Parse a nested replacement field of a dynamic width or precision, starting after its `{`.
        const char* ParseDynamicArgument(ParseContext& ctx, const char* it, const char* end, uint32_t& argIndex)
        {
            if (it != end && ASCII::IsDigit(*it))
            {
                uint32_t index = 0;
                it = ParseNumber(ctx, it, end, index);
                if (ctx.HasError())
                    return it;

                argIndex = ctx.CheckArgIndex(index);
            }
            else
            {
                argIndex = ctx.NextArgIndex();
            }

            if (ctx.HasError())
                return it;

            if (it == end || *it != '}')
            {
                ctx.ReportError("Invalid format string: dynamic width or precision must be '{}' or '{n}'");
                return it;
            }

            return it + 1;
        }


        const char* ParseFillAndAlign(ParseContext& ctx, const char* it, const char* end, FormatSpec& spec)
        {
            const uint32_t fillSize = Math::Max(UTF8::GetSequenceSize(*it), 1u);
            const bool hasFill = static_cast<uint32_t>(end - it) > fillSize && TryParseAlign(it[fillSize], spec.m_align);
            if (hasFill)
            {
                if (*it == '{' || *it == '}')
                {
                    ctx.ReportError("Invalid format string: '{' and '}' can't be used as fill characters");
                    return it;
                }

                memcpy(spec.m_fill, it, fillSize);
                spec.m_fillSize = static_cast<uint8_t>(fillSize);
                return it + fillSize + 1;
            }

            if (TryParseAlign(*it, spec.m_align))
                return it + 1;

            return it;
        }


        const char* ParseWidth(ParseContext& ctx, const char* it, const char* end, FormatSpec& spec)
        {
            if (it == end)
                return it;

            if (ASCII::IsDigit(*it))
                return ParseNumber(ctx, it, end, spec.m_width);

            if (*it == '{')
                return ParseDynamicArgument(ctx, it + 1, end, spec.m_widthArgIndex);

            return it;
        }


        //! @brief Parse a precision, starting after its `.`.
        const char* ParsePrecision(ParseContext& ctx, const char* it, const char* end, FormatSpec& spec)
        {
            if (it != end && ASCII::IsDigit(*it))
                return ParseNumber(ctx, it, end, spec.m_precision);

            if (it != end && *it == '{')
                return ParseDynamicArgument(ctx, it + 1, end, spec.m_precisionArgIndex);

            ctx.ReportError("Invalid format string: missing precision after '.'");
            return it;
        }


        struct ParsedFlags final
        {
            bool m_hasSign = false;
            bool m_hasPrecision = false;
        };


        void ValidateSpec(ParseContext& ctx, const FormatSpec& spec, const ParsedFlags flags, const SpecFeatures allowedFeatures,
                          const char* allowedTypes)
        {
            if (flags.m_hasSign && !Bit::AllSet(allowedFeatures, SpecFeatures::kSign))
            {
                ctx.ReportError("Invalid format string: sign is not allowed for this argument type");
                return;
            }

            if (spec.m_alternate && !Bit::AllSet(allowedFeatures, SpecFeatures::kAlternate))
            {
                ctx.ReportError("Invalid format string: '#' is not allowed for this argument type");
                return;
            }

            if (spec.m_zeroPad && !Bit::AllSet(allowedFeatures, SpecFeatures::kZeroPad))
            {
                ctx.ReportError("Invalid format string: '0' is not allowed for this argument type");
                return;
            }

            if (flags.m_hasPrecision && !Bit::AllSet(allowedFeatures, SpecFeatures::kPrecision))
            {
                ctx.ReportError("Invalid format string: precision is not allowed for this argument type");
                return;
            }

            const bool isTypeAllowed =
                spec.m_type == '\0' || allowedTypes == nullptr || strchr(allowedTypes, spec.m_type) != nullptr;
            if (!isTypeAllowed)
                ctx.ReportError("Invalid format string: invalid presentation type for this argument type");
        }


        template<class T>
        uint64_t ReadInteger(const void* value, bool& isNegative)
        {
            T result;
            memcpy(&result, value, sizeof(T));

            if constexpr (std::is_signed_v<T>)
            {
                isNegative = result < 0;
                return isNegative ? 0 - static_cast<uint64_t>(result) : static_cast<uint64_t>(result);
            }
            else
            {
                isNegative = false;
                return result;
            }
        }


        uint64_t ReadIntegerArgument(const Internal::FormatArg& arg, bool& isNegative)
        {
            switch (arg.m_integerSize)
            {
            case -1:
                return ReadInteger<int8_t>(arg.m_value, isNegative);
            case -2:
                return ReadInteger<int16_t>(arg.m_value, isNegative);
            case -4:
                return ReadInteger<int32_t>(arg.m_value, isNegative);
            case -8:
                return ReadInteger<int64_t>(arg.m_value, isNegative);
            case 1:
                return ReadInteger<uint8_t>(arg.m_value, isNegative);
            case 2:
                return ReadInteger<uint16_t>(arg.m_value, isNegative);
            case 4:
                return ReadInteger<uint32_t>(arg.m_value, isNegative);
            case 8:
                return ReadInteger<uint64_t>(arg.m_value, isNegative);
            default:
                isNegative = false;
                return 0;
            }
        }


        //! @brief Handle a `}` in the format string. Returns the position after the escaped brace or nullptr on error.
        const char* ProcessClosingBrace(ParseContext& parseCtx, OutputBuffer& output, const char* it, const char* end)
        {
            if (it + 1 == end || it[1] != '}')
            {
                parseCtx.ReportError("Invalid format string: '}' must be escaped as '}}'");
                return nullptr;
            }

            output.Append('}');
            return it + 2;
        }


        //! @brief Handle a `{` in the format string: an escaped brace or a replacement field.
        //!
        //! Returns the position after the escaped brace or the replacement field, or nullptr on error.
        const char* ProcessOpeningBrace(ParseContext& parseCtx, FormatContext& formatCtx, const Internal::FormatArg* args,
                                        const char* it, const char* end)
        {
            ++it;
            if (it == end)
            {
                parseCtx.ReportError("Invalid format string: unmatched '{'");
                return nullptr;
            }

            if (*it == '{')
            {
                formatCtx.Out().Append('{');
                return it + 1;
            }

            uint32_t argIndex = FormatSpec::kNoArgument;
            if (ASCII::IsDigit(*it))
            {
                uint32_t index = 0;
                it = ParseNumber(parseCtx, it, end, index);
                if (!parseCtx.HasError())
                    argIndex = parseCtx.CheckArgIndex(index);
            }
            else
            {
                argIndex = parseCtx.NextArgIndex();
            }

            if (parseCtx.HasError())
                return nullptr;

            if (it != end && *it == ':')
            {
                ++it;
            }
            else if (it == end || *it != '}')
            {
                parseCtx.ReportError("Invalid format string: expected ':' or '}' after the argument index");
                return nullptr;
            }

            parseCtx.AdvanceTo(it);

            const Internal::FormatArg& arg = args[argIndex];
            if (!arg.m_format(arg.m_value, parseCtx, formatCtx))
                return nullptr;

            return parseCtx.begin() + 1;
        }
    } // namespace


    void OutputBuffer::AppendSlow(const char* data, uint32_t size)
    {
        while (size > 0)
        {
            if (m_size == m_capacity)
            {
                m_grow(*this, m_size + size);

                // The destination is full, the rest of the output is dropped.
                if (m_size == m_capacity)
                    return;
            }

            const uint32_t chunkSize = Math::Min(size, m_capacity - m_size);
            memcpy(m_data + m_size, data, chunkSize);
            m_size += chunkSize;
            data += chunkSize;
            size -= chunkSize;
        }
    }


    void OutputBuffer::AppendFillSlow(uint32_t count, const char c)
    {
        while (count > 0)
        {
            if (m_size == m_capacity)
            {
                m_grow(*this, m_size + count);

                if (m_size == m_capacity)
                    return;
            }

            const uint32_t chunkSize = Math::Min(count, m_capacity - m_size);
            memset(m_data + m_size, c, chunkSize);
            m_size += chunkSize;
            count -= chunkSize;
        }
    }


    ParseContext::ParseContext(const festd::string_view fmt, const uint32_t argCount)
        : m_begin(fmt.data())
        , m_end(fmt.data() + fmt.size())
        , m_argCount(argCount)
    {
    }


    uint32_t ParseContext::NextArgIndex()
    {
        if (m_indexing == Indexing::kManual)
        {
            ReportError("Invalid format string: can't switch from manual to automatic argument indexing");
            return FormatSpec::kNoArgument;
        }

        m_indexing = Indexing::kAutomatic;
        if (m_nextArgIndex >= m_argCount)
        {
            ReportError("Invalid format string: not enough arguments");
            return FormatSpec::kNoArgument;
        }

        return m_nextArgIndex++;
    }


    uint32_t ParseContext::CheckArgIndex(const uint32_t index)
    {
        if (m_indexing == Indexing::kAutomatic)
        {
            ReportError("Invalid format string: can't switch from automatic to manual argument indexing");
            return FormatSpec::kNoArgument;
        }

        m_indexing = Indexing::kManual;
        if (index >= m_argCount)
        {
            ReportError("Invalid format string: argument index out of range");
            return FormatSpec::kNoArgument;
        }

        return index;
    }


    void ParseContext::ReportError(const char* message)
    {
        if (m_hasError)
            return;

        m_hasError = true;
        Trace::AssertionReport(SourceLocation::Current(), message, ASCII::Length(message));
        FE_DebugBreak();
    }


    FormatSpec FormatContext::ResolveDynamic(const FormatSpec& spec) const
    {
        FormatSpec result = spec;
        if (spec.m_widthArgIndex != FormatSpec::kNoArgument)
        {
            result.m_width = GetSizeArgument(spec.m_widthArgIndex);
            result.m_widthArgIndex = FormatSpec::kNoArgument;
        }

        if (spec.m_precisionArgIndex != FormatSpec::kNoArgument)
        {
            result.m_precision = GetSizeArgument(spec.m_precisionArgIndex);
            result.m_precisionArgIndex = FormatSpec::kNoArgument;
        }

        return result;
    }


    uint32_t FormatContext::GetSizeArgument(const uint32_t index) const
    {
        FE_AssertDebug(index < m_argCount);

        const Internal::FormatArg& arg = m_args[index];
        FE_Assert(arg.m_integerSize != 0, "Dynamic width and precision arguments must be integers");

        bool isNegative = false;
        const uint64_t value = ReadIntegerArgument(arg, isNegative);
        FE_Assert(!isNegative, "Dynamic width and precision arguments must not be negative");
        if (isNegative)
            return 0;

        return static_cast<uint32_t>(Math::Min<uint64_t>(value, kMaxSpecNumber));
    }


    const char* ParseFormatSpec(ParseContext& ctx, FormatSpec& spec, const SpecFeatures allowedFeatures, const char* allowedTypes)
    {
        const char* it = ctx.begin();
        const char* end = ctx.end();
        if (it == end || *it == '}')
            return it;

        it = ParseFillAndAlign(ctx, it, end, spec);
        if (ctx.HasError())
            return it;

        ParsedFlags flags;
        if (it != end && TryParseSign(*it, spec.m_sign))
        {
            flags.m_hasSign = true;
            ++it;
        }

        if (it != end && *it == '#')
        {
            spec.m_alternate = true;
            ++it;
        }

        if (it != end && *it == '0')
        {
            spec.m_zeroPad = true;
            ++it;
        }

        it = ParseWidth(ctx, it, end, spec);
        if (ctx.HasError())
            return it;

        if (it != end && *it == '.')
        {
            flags.m_hasPrecision = true;
            it = ParsePrecision(ctx, it + 1, end, spec);
            if (ctx.HasError())
                return it;
        }

        if (it != end && *it == 'L')
        {
            ctx.ReportError("Invalid format string: locale-specific formatting is not supported");
            return it;
        }

        if (it != end && *it != '}' && *it != '{')
            spec.m_type = *it++;

        ValidateSpec(ctx, spec, flags, allowedFeatures, allowedTypes);
        return it;
    }


    const char* ParsePaddingSpec(ParseContext& ctx, FormatSpec& spec)
    {
        const char* it = ctx.begin();
        const char* end = ctx.end();
        if (it == end || *it == '}')
            return it;

        it = ParseFillAndAlign(ctx, it, end, spec);
        if (ctx.HasError())
            return it;

        return ParseWidth(ctx, it, end, spec);
    }


    void WritePadded(OutputBuffer& output, const festd::string_view text, const FormatSpec& spec, const Align defaultAlign)
    {
        if (spec.m_width == 0)
        {
            output.Append(text);
            return;
        }

        const uint32_t width = UTF8::CountCodepoints(text.data(), text.size());
        WritePaddedText(output, text.data(), text.size(), width, spec, defaultAlign);
    }


    void Internal::WritePaddedField(OutputBuffer& output, const FormatSpec& spec, const Align defaultAlign,
                                    const WriteFieldFunc write, const void* context)
    {
        MeasuringOutputBuffer measure;
        write(measure, context);

        const Padding padding = CalculatePadding(spec, measure.Finish(), defaultAlign);
        WriteFill(output, spec, padding.m_left);
        write(output, context);
        WriteFill(output, spec, padding.m_right);
    }


    const char* ValueFormatter<festd::string_view>::Parse(ParseContext& ctx)
    {
        return ParseFormatSpec(ctx, m_spec, SpecFeatures::kPrecision, "s?");
    }


    void ValueFormatter<festd::string_view>::Format(const festd::string_view value, FormatContext& ctx) const
    {
        const FormatSpec spec = ctx.Resolve(m_spec);
        OutputBuffer& output = ctx.Out();

        if (spec.m_type == '?')
        {
            WriteEscapedPadded(output, value.data(), value.size(), '"', spec);
            return;
        }

        if (spec.m_width == 0 && !spec.HasPrecision())
        {
            output.Append(value);
            return;
        }

        uint32_t width = 0;
        uint32_t size = value.size();
        if (spec.HasPrecision())
            size = UTF8::GetPrefixByteSize(value.data(), size, spec.m_precision, width);
        else
            width = UTF8::CountCodepoints(value.data(), size);

        WritePaddedText(output, value.data(), size, width, spec, Align::kLeft);
    }


    const char* ValueFormatter<char>::Parse(ParseContext& ctx)
    {
        const char* it = ParseFormatSpec(ctx, m_spec, SpecFeatures::kNumeric, "bBcdoxX?");
        if (!ctx.HasError() && IsTextPresentation(m_spec.m_type))
            ValidateTextPresentation(ctx, m_spec);

        return it;
    }


    void ValueFormatter<char>::Format(const char value, FormatContext& ctx) const
    {
        const FormatSpec spec = ctx.Resolve(m_spec);
        switch (spec.m_type)
        {
        case '\0':
        case 'c':
            WritePaddedText(ctx.Out(), &value, 1, 1, spec, Align::kLeft);
            break;
        case '?':
            WriteEscapedPadded(ctx.Out(), &value, 1, '\'', spec);
            break;
        default:
            WriteInteger(ctx.Out(), static_cast<uint8_t>(value), false, spec);
            break;
        }
    }


    const char* ValueFormatter<bool>::Parse(ParseContext& ctx)
    {
        const char* it = ParseFormatSpec(ctx, m_spec, SpecFeatures::kNumeric, "bBdosxX");
        if (!ctx.HasError() && IsTextPresentation(m_spec.m_type))
            ValidateTextPresentation(ctx, m_spec);

        return it;
    }


    void ValueFormatter<bool>::Format(const bool value, FormatContext& ctx) const
    {
        const FormatSpec spec = ctx.Resolve(m_spec);
        if (IsTextPresentation(spec.m_type))
        {
            const char* text = value ? "true" : "false";
            const uint32_t size = value ? 4 : 5;
            WritePaddedText(ctx.Out(), text, size, size, spec, Align::kLeft);
            return;
        }

        WriteInteger(ctx.Out(), value ? 1 : 0, false, spec);
    }


    const char* Internal::IntegerFormatterBase::Parse(ParseContext& ctx)
    {
        const char* it = ParseFormatSpec(ctx, m_spec, SpecFeatures::kNumeric, "bBcdoxX");
        if (!ctx.HasError() && m_spec.m_type == 'c')
            ValidateTextPresentation(ctx, m_spec);

        return it;
    }


    void Internal::IntegerFormatterBase::FormatSigned(const int64_t value, FormatContext& ctx) const
    {
        WriteSigned(ctx.Out(), value, ctx.Resolve(m_spec));
    }


    void Internal::IntegerFormatterBase::FormatUnsigned(const uint64_t value, FormatContext& ctx) const
    {
        WriteInteger(ctx.Out(), value, false, ctx.Resolve(m_spec));
    }


    const char* ValueFormatter<double>::Parse(ParseContext& ctx)
    {
        return ParseFormatSpec(ctx, m_spec, SpecFeatures::kAll, "aAeEfFgG");
    }


    void ValueFormatter<double>::Format(const double value, FormatContext& ctx) const
    {
        WriteFloat(ctx.Out(), value, ctx.Resolve(m_spec));
    }


    const char* ValueFormatter<float>::Parse(ParseContext& ctx)
    {
        return ParseFormatSpec(ctx, m_spec, SpecFeatures::kAll, "aAeEfFgG");
    }


    void ValueFormatter<float>::Format(const float value, FormatContext& ctx) const
    {
        WriteFloat(ctx.Out(), value, ctx.Resolve(m_spec));
    }


    const char* ValueFormatter<const void*>::Parse(ParseContext& ctx)
    {
        return ParseFormatSpec(ctx, m_spec, SpecFeatures::kZeroPad, "pP");
    }


    void ValueFormatter<const void*>::Format(const void* value, FormatContext& ctx) const
    {
        FormatSpec spec = ctx.Resolve(m_spec);
        spec.m_type = spec.m_type == 'P' ? 'X' : 'x';
        spec.m_alternate = true;
        WriteInteger(ctx.Out(), reinterpret_cast<uintptr_t>(value), false, spec);
    }


    const char* ValueFormatter<Uuid>::Parse(ParseContext& ctx)
    {
        return ParseFormatSpec(ctx, m_spec, SpecFeatures::kNone, "xX");
    }


    void ValueFormatter<Uuid>::Format(const Uuid& value, FormatContext& ctx) const
    {
        static constexpr uint32_t kGroupSizes[] = { 4, 2, 2, 2, 6 };

        const FormatSpec spec = ctx.Resolve(m_spec);
        const char* digits = spec.m_type == 'x' ? kLowerDigits : kUpperDigits;

        char buffer[36];
        uint32_t size = 0;
        uint32_t byteIndex = 0;
        for (const uint32_t groupSize : kGroupSizes)
        {
            if (size > 0)
                buffer[size++] = '-';

            for (uint32_t index = 0; index < groupSize; ++index)
            {
                const uint8_t byte = value.m_bytes[byteIndex++];
                buffer[size++] = digits[byte >> 4];
                buffer[size++] = digits[byte & 0xf];
            }
        }

        WritePaddedText(ctx.Out(), buffer, size, size, spec, Align::kLeft);
    }


    bool Internal::FinishParse(ParseContext& ctx)
    {
        if (ctx.HasError())
            return false;

        if (ctx.begin() == ctx.end() || *ctx.begin() != '}')
        {
            ctx.ReportError("Invalid format string: unexpected characters in the format specification");
            return false;
        }

        return true;
    }


    void Internal::VFormat(OutputBuffer& output, const festd::string_view fmt, const FormatArg* args, const uint32_t argCount)
    {
        ParseContext parseCtx{ fmt, argCount };
        FormatContext formatCtx{ output, args, argCount };

        const char* it = fmt.data();
        const char* end = it + fmt.size();
        const char* literalBegin = it;
        while (it != end)
        {
            const char c = *it;
            if (c != '{' && c != '}')
            {
                ++it;
                continue;
            }

            output.Append(literalBegin, static_cast<uint32_t>(it - literalBegin));

            const char* next = c == '{' ? ProcessOpeningBrace(parseCtx, formatCtx, args, it, end)
                                        : ProcessClosingBrace(parseCtx, output, it, end);
            if (next == nullptr)
            {
                // Keep the unformatted rest of the string so that the output still shows what was meant to be printed.
                output.Append(it, static_cast<uint32_t>(end - it));
                return;
            }

            it = next;
            literalBegin = it;
        }

        output.Append(literalBegin, static_cast<uint32_t>(end - literalBegin));
    }
} // namespace FE::Fmt
