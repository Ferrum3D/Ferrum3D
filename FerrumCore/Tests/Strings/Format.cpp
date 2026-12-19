#include <Core/Math/UUID.h>
#include <Core/Strings/Format.h>
#include <gtest/gtest.h>
#include <limits>

using namespace FE;

namespace
{
    struct Point final
    {
        float m_x = 0.0f;
        float m_y = 0.0f;
    };


    struct Counter final
    {
        int32_t m_value = 0;
    };


    struct NotFormattable final
    {
    };


    enum class NotFormattableEnum
    {
        kValue,
    };


    struct AppendOnlyBuffer final
    {
        void append(const char* data, const uint32_t size)
        {
            m_data.append(data, size);
            ++m_appendCount;
        }

        festd::string m_data;
        uint32_t m_appendCount = 0;
    };
} // namespace


//! Formats both coordinates with the float specification of the replacement field.
template<>
struct FE::Fmt::ValueFormatter<Point> : public FE::Fmt::ValueFormatter<float>
{
    void Format(const Point& value, FormatContext& ctx) const
    {
        ctx.Out().Append('(');
        ValueFormatter<float>::Format(value.m_x, ctx);
        ctx.Out().Append(", ");
        ValueFormatter<float>::Format(value.m_y, ctx);
        ctx.Out().Append(')');
    }
};


//! A formatter without Parse accepts no format specification.
template<>
struct FE::Fmt::ValueFormatter<Counter>
{
    void Format(const Counter& value, FormatContext& ctx) const
    {
        ctx.Out().Append("Counter=");
        ValueFormatter<int32_t>{}.Format(value.m_value, ctx);
    }
};


static_assert(Fmt::Formattable<int32_t>);
static_assert(Fmt::Formattable<const uint64_t&>);
static_assert(Fmt::Formattable<char>);
static_assert(Fmt::Formattable<bool>);
static_assert(Fmt::Formattable<double>);
static_assert(Fmt::Formattable<const char*>);
static_assert(Fmt::Formattable<char[8]>);
static_assert(Fmt::Formattable<festd::string>);
static_assert(Fmt::Formattable<festd::fixed_string>);
static_assert(Fmt::Formattable<festd::string_view>);
static_assert(Fmt::Formattable<std::string_view>);
static_assert(Fmt::Formattable<Env::Name>);
static_assert(Fmt::Formattable<Uuid>);
static_assert(Fmt::Formattable<int*>);
static_assert(Fmt::Formattable<std::nullptr_t>);
static_assert(Fmt::Formattable<Point>);
static_assert(Fmt::Formattable<Counter>);

static_assert(!Fmt::Formattable<NotFormattable>);
static_assert(!Fmt::Formattable<NotFormattableEnum>);
static_assert(!Fmt::Formattable<wchar_t>);
static_assert(!Fmt::Formattable<char32_t>);
static_assert(!Fmt::Formattable<int[4]>);
static_assert(!Fmt::Formattable<void (*)()>);


TEST(Format, Escape)
{
    EXPECT_EQ(Fmt::Format("qqq{{"), "qqq{");
    EXPECT_EQ(Fmt::Format("{{qqq"), "{qqq");
    EXPECT_EQ(Fmt::Format("{{"), "{");
    EXPECT_EQ(Fmt::Format("qqq{{qqq"), "qqq{qqq");

    EXPECT_EQ(Fmt::Format("qqq}}"), "qqq}");
    EXPECT_EQ(Fmt::Format("}}qqq"), "}qqq");
    EXPECT_EQ(Fmt::Format("}}"), "}");
    EXPECT_EQ(Fmt::Format("qqq}}qqq"), "qqq}qqq");

    EXPECT_EQ(Fmt::Format("{{}}"), "{}");
    EXPECT_EQ(Fmt::Format("}}{{"), "}{");
    EXPECT_EQ(Fmt::Format("}}}}"), "}}");
    EXPECT_EQ(Fmt::Format("{{{{"), "{{");

    EXPECT_EQ(Fmt::Format("{{{}}}", 0), "{0}");
}


TEST(Format, Fixed)
{
    EXPECT_EQ(Fmt::FixedFormat("{} + {} = {}", 2, 2, 5), "2 + 2 = 5");
}


TEST(Format, HexadecimalNumbers)
{
    EXPECT_EQ(Fmt::Format("{:x}", UINT64_C(0x1234abcdef)), "1234abcdef");
}


TEST(Format, ManualIndices)
{
    EXPECT_EQ(Fmt::Format("{1} {0} {0} {2}", 0, 1, 2), "1 0 0 2");
    EXPECT_EQ(Fmt::Format("{1:>3}|{0:<3}|", 1, 2), "  2|1  |");
}


TEST(Format, UUID)
{
    const Uuid uuid("62e1b7a1-c14a-4129-ac57-7e77289123e9");
    EXPECT_EQ(Fmt::Format("{}", uuid), "62E1B7A1-C14A-4129-AC57-7E77289123E9");
    EXPECT_EQ(Fmt::Format("Asset loader for `{}` not found", uuid),
              "Asset loader for `62E1B7A1-C14A-4129-AC57-7E77289123E9` not found");
    EXPECT_EQ(Fmt::Format("{:x}", uuid), "62e1b7a1-c14a-4129-ac57-7e77289123e9");
    EXPECT_EQ(Fmt::Format("[{:>38X}]", uuid), "[  62E1B7A1-C14A-4129-AC57-7E77289123E9]");
}


TEST(Format, Strings)
{
    const char* constString = "const char pointer";
    char mutableString[] = "mutable char array";

    EXPECT_EQ(Fmt::Format("{}", "literal"), "literal");
    EXPECT_EQ(Fmt::Format("{}", constString), "const char pointer");
    EXPECT_EQ(Fmt::Format("{}", mutableString), "mutable char array");
    EXPECT_EQ(Fmt::Format("{}", static_cast<char*>(mutableString)), "mutable char array");
    EXPECT_EQ(Fmt::Format("{}", festd::string_view("slice")), "slice");
    EXPECT_EQ(Fmt::Format("{}", std::string_view("std slice")), "std slice");
    EXPECT_EQ(Fmt::Format("{}", festd::string("str")), festd::string("str"));
    EXPECT_EQ(Fmt::Format("{}", festd::fixed_string("fixed")), "fixed");
    EXPECT_EQ(Fmt::Format("{}", festd::string("loooooooooooooooooooooooooooooong str")),
              festd::string("loooooooooooooooooooooooooooooong str"));
    EXPECT_EQ(Fmt::Format("{}", Env::Name{ "name" }), "name");
    EXPECT_EQ(Fmt::Format("[{}]", Env::Name{}), "[]");

    char partiallyFilled[16] = "abc";
    EXPECT_EQ(Fmt::Format("{}", partiallyFilled), "abc");
}


TEST(Format, StringSpecs)
{
    EXPECT_EQ(Fmt::Format("{:6}|", "abc"), "abc   |");
    EXPECT_EQ(Fmt::Format("{:<6}|", "abc"), "abc   |");
    EXPECT_EQ(Fmt::Format("{:>6}|", "abc"), "   abc|");
    EXPECT_EQ(Fmt::Format("{:^7}|", "abc"), "  abc  |");
    EXPECT_EQ(Fmt::Format("{:^6}|", "abc"), " abc  |");
    EXPECT_EQ(Fmt::Format("{:-^9}", "abc"), "---abc---");
    EXPECT_EQ(Fmt::Format("{:s}", "abc"), "abc");
    EXPECT_EQ(Fmt::Format("{:2}", "abcdef"), "abcdef");
    EXPECT_EQ(Fmt::Format("{:.2}", "abcdef"), "ab");
    EXPECT_EQ(Fmt::Format("{:.10}", "abcdef"), "abcdef");
    EXPECT_EQ(Fmt::Format("{:5.2}|", "abcdef"), "ab   |");
    EXPECT_EQ(Fmt::Format("{:.0}|", "abcdef"), "|");
    EXPECT_EQ(Fmt::Format("{:>8}", festd::string("str")), "     str");
}


TEST(Format, UnicodeWidth)
{
    EXPECT_EQ(Fmt::Format("{:5}|", "\xe4\xb8\xad\xe6\x96\x87"), "\xe4\xb8\xad\xe6\x96\x87   |");
    EXPECT_EQ(Fmt::Format("{:.1}", "\xe4\xb8\xad\xe6\x96\x87"), "\xe4\xb8\xad");
    EXPECT_EQ(Fmt::Format("{:→>5}", "ab"), "→→→ab");
    EXPECT_EQ(Fmt::Format("{:→^4}", 7), "→7→→");
}


TEST(Format, DebugStrings)
{
    EXPECT_EQ(Fmt::Format("{:?}", "abc"), "\"abc\"");
    EXPECT_EQ(Fmt::Format("{:?}", "a\"b'c\n\t\r\\"), "\"a\\\"b'c\\n\\t\\r\\\\\"");
    EXPECT_EQ(Fmt::Format("{:?}", "\x01\x7f"), "\"\\u{1}\\u{7f}\"");
    EXPECT_EQ(Fmt::Format("{:?}", "\xe4\xb8\xad"), "\"\xe4\xb8\xad\"");
    EXPECT_EQ(Fmt::Format("{:>7?}", "ab"), "   \"ab\"");
    EXPECT_EQ(Fmt::Format("{:?}", 'a'), "'a'");
    EXPECT_EQ(Fmt::Format("{:?}", '\''), "'\\''");
    EXPECT_EQ(Fmt::Format("{:?}", '"'), "'\"'");
    EXPECT_EQ(Fmt::Format("{:?}", '\n'), "'\\n'");
}


TEST(Format, Integers)
{
    EXPECT_EQ(Fmt::Format("{}", 42), "42");
    EXPECT_EQ(Fmt::Format("{}", -42), "-42");
    EXPECT_EQ(Fmt::Format("{:d}", 42u), "42");
    EXPECT_EQ(Fmt::Format("{}", std::numeric_limits<int64_t>::min()), "-9223372036854775808");
    EXPECT_EQ(Fmt::Format("{}", std::numeric_limits<uint64_t>::max()), "18446744073709551615");
    EXPECT_EQ(Fmt::Format("{}", static_cast<uint8_t>(200)), "200");
    EXPECT_EQ(Fmt::Format("{}", static_cast<int8_t>(-100)), "-100");

    EXPECT_EQ(Fmt::Format("{:x}", 255), "ff");
    EXPECT_EQ(Fmt::Format("{:X}", 255), "FF");
    EXPECT_EQ(Fmt::Format("{:#x}", 255), "0xff");
    EXPECT_EQ(Fmt::Format("{:#X}", 255), "0XFF");
    EXPECT_EQ(Fmt::Format("{:x}", -255), "-ff");
    EXPECT_EQ(Fmt::Format("{:x}", std::numeric_limits<uint64_t>::max()), "ffffffffffffffff");
    EXPECT_EQ(Fmt::Format("{:b}", 5), "101");
    EXPECT_EQ(Fmt::Format("{:#b}", 5), "0b101");
    EXPECT_EQ(Fmt::Format("{:#B}", 5), "0B101");
    EXPECT_EQ(Fmt::Format("{:b}", 0), "0");
    EXPECT_EQ(Fmt::Format("{:o}", 8), "10");
    EXPECT_EQ(Fmt::Format("{:#o}", 8), "010");
    EXPECT_EQ(Fmt::Format("{:#o}", 0), "0");
    EXPECT_EQ(Fmt::Format("{:c}", 65), "A");
    EXPECT_EQ(Fmt::Format("{:c}", 0x4e2d), "\xe4\xb8\xad");
}


TEST(Format, IntegerSignAndPadding)
{
    EXPECT_EQ(Fmt::Format("{:+}", 5), "+5");
    EXPECT_EQ(Fmt::Format("{:+}", -5), "-5");
    EXPECT_EQ(Fmt::Format("{: }", 5), " 5");
    EXPECT_EQ(Fmt::Format("{:-}", 5), "5");

    EXPECT_EQ(Fmt::Format("{:5}", 42), "   42");
    EXPECT_EQ(Fmt::Format("{:<5}|", 42), "42   |");
    EXPECT_EQ(Fmt::Format("{:^5}|", 42), " 42  |");
    EXPECT_EQ(Fmt::Format("{:*^6}", 42), "**42**");
    EXPECT_EQ(Fmt::Format("{:05}", 42), "00042");
    EXPECT_EQ(Fmt::Format("{:05}", -42), "-0042");
    EXPECT_EQ(Fmt::Format("{:+05}", 42), "+0042");
    EXPECT_EQ(Fmt::Format("{:#010x}", 255), "0x000000ff");
    EXPECT_EQ(Fmt::Format("{:<05}|", 42), "42   |");
    EXPECT_EQ(Fmt::Format("{:#>8x}", 255), "######ff");
    EXPECT_EQ(Fmt::Format("{:1}", 12345), "12345");
}


TEST(Format, DynamicWidthAndPrecision)
{
    EXPECT_EQ(Fmt::Format("{:{}}", 42, 5), "   42");
    EXPECT_EQ(Fmt::Format("{:>{}}", "ab", 4), "  ab");
    EXPECT_EQ(Fmt::Format("{0:{1}}", 42, 4), "  42");
    EXPECT_EQ(Fmt::Format("{:.{}f}", 3.14159, 2), "3.14");
    EXPECT_EQ(Fmt::Format("{:{}.{}f}", 3.14159, 8, 3), "   3.142");
    EXPECT_EQ(Fmt::Format("{0:{2}.{1}}", "abcdef", static_cast<uint8_t>(3), 5ull), "abc  ");
}


TEST(Format, Floats)
{
    EXPECT_EQ(Fmt::Format("{}", 1.5), "1.5");
    EXPECT_EQ(Fmt::Format("{}", 100.0), "100");
    EXPECT_EQ(Fmt::Format("{}", 123456.0), "123456");
    EXPECT_EQ(Fmt::Format("{}", 1e5), "1e+05");
    EXPECT_EQ(Fmt::Format("{}", 1e20), "1e+20");
    EXPECT_EQ(Fmt::Format("{}", 1.5e300), "1.5e+300");
    EXPECT_EQ(Fmt::Format("{}", 0.001), "0.001");
    EXPECT_EQ(Fmt::Format("{}", 1e-5), "1e-05");
    EXPECT_EQ(Fmt::Format("{}", 1.0 / 3.0), "0.3333333333333333");
    EXPECT_EQ(Fmt::Format("{}", 0.0), "0");
    EXPECT_EQ(Fmt::Format("{}", -0.0), "-0");
    EXPECT_EQ(Fmt::Format("{}", -2.5), "-2.5");
    EXPECT_EQ(Fmt::Format("{}", 0.1f), "0.1");
    EXPECT_EQ(Fmt::Format("{}", 16777216.0f), "16777216");
    EXPECT_EQ(Fmt::Format("{}", std::numeric_limits<double>::max()), "1.7976931348623157e+308");
    EXPECT_EQ(Fmt::Format("{}", -1e20f), "-1e+20");
}


TEST(Format, FloatSpecs)
{
    EXPECT_EQ(Fmt::Format("{:.2f}", 3.14159), "3.14");
    EXPECT_EQ(Fmt::Format("{:f}", 1.5), "1.500000");
    EXPECT_EQ(Fmt::Format("{:F}", 1.5), "1.500000");
    EXPECT_EQ(Fmt::Format("{:e}", 1234.5), "1.234500e+03");
    EXPECT_EQ(Fmt::Format("{:.3e}", 1234.56), "1.235e+03");
    EXPECT_EQ(Fmt::Format("{:E}", 1.5), "1.500000E+00");
    EXPECT_EQ(Fmt::Format("{:g}", 1234567.0), "1.23457e+06");
    EXPECT_EQ(Fmt::Format("{:g}", 0.0001), "0.0001");
    EXPECT_EQ(Fmt::Format("{:G}", 1e-10), "1E-10");
    EXPECT_EQ(Fmt::Format("{:.3}", 3.14159), "3.14");
    EXPECT_EQ(Fmt::Format("{:.3}", 1234.0), "1.23e+03");
    EXPECT_EQ(Fmt::Format("{:a}", 1.0), "1p+0");
    EXPECT_EQ(Fmt::Format("{:A}", 0.5), "1P-1");
    EXPECT_EQ(Fmt::Format("{:.2a}", 1.0), "1.00p+0");
    EXPECT_EQ(Fmt::Format("{:.2f}", 0.125f), "0.12");
}


TEST(Format, FloatAlternateForm)
{
    EXPECT_EQ(Fmt::Format("{:#}", 1.0), "1.");
    EXPECT_EQ(Fmt::Format("{:#}", 1e20), "1.e+20");
    EXPECT_EQ(Fmt::Format("{:#}", 1.5), "1.5");
    EXPECT_EQ(Fmt::Format("{:#.0f}", 1.0), "1.");
    EXPECT_EQ(Fmt::Format("{:#.0e}", 1.0), "1.e+00");
    EXPECT_EQ(Fmt::Format("{:#g}", 1.0), "1.00000");
    EXPECT_EQ(Fmt::Format("{:#.3g}", 0.0001), "0.000100");
    EXPECT_EQ(Fmt::Format("{:#g}", 1e20), "1.00000e+20");
    EXPECT_EQ(Fmt::Format("{:#g}", 0.0), "0.00000");
}


TEST(Format, FloatSignAndPadding)
{
    EXPECT_EQ(Fmt::Format("{:+08.3f}", -3.14159), "-003.142");
    EXPECT_EQ(Fmt::Format("{:+08.3f}", 3.14159), "+003.142");
    EXPECT_EQ(Fmt::Format("{: .1f}", 2.0), " 2.0");
    EXPECT_EQ(Fmt::Format("{:<8.1f}|", 2.0), "2.0     |");
    EXPECT_EQ(Fmt::Format("{:^9.1f}|", 2.0), "   2.0   |");
    EXPECT_EQ(Fmt::Format("{:08}", -1.5), "-00001.5");
}


TEST(Format, FloatNonFinite)
{
    constexpr double kInf = std::numeric_limits<double>::infinity();
    constexpr double kNan = std::numeric_limits<double>::quiet_NaN();

    EXPECT_EQ(Fmt::Format("{}", kInf), "inf");
    EXPECT_EQ(Fmt::Format("{}", -kInf), "-inf");
    EXPECT_EQ(Fmt::Format("{:+}", kInf), "+inf");
    EXPECT_EQ(Fmt::Format("{:F}", kInf), "INF");
    EXPECT_EQ(Fmt::Format("{:.3f}", kNan), "nan");
    EXPECT_EQ(Fmt::Format("{:E}", kNan), "NAN");
    EXPECT_EQ(Fmt::Format("{:06}", kInf), "   inf");
}


TEST(Format, LongFloats)
{
    const festd::string maxDouble = Fmt::Format("{:f}", std::numeric_limits<double>::max());
    EXPECT_EQ(maxDouble.size(), 316);
    EXPECT_TRUE(maxDouble.starts_with("179769313486231570"));
    EXPECT_TRUE(maxDouble.ends_with(".000000"));

    const festd::string longPrecision = Fmt::Format("{:.600f}", 1.0);
    EXPECT_EQ(longPrecision.size(), 602);
    EXPECT_TRUE(longPrecision.starts_with("1.000"));
}


TEST(Format, CharsAndBools)
{
    EXPECT_EQ(Fmt::Format("{}", 'x'), "x");
    EXPECT_EQ(Fmt::Format("{:c}", 'x'), "x");
    EXPECT_EQ(Fmt::Format("{:3}|", 'x'), "x  |");
    EXPECT_EQ(Fmt::Format("{:>3}", 'x'), "  x");
    EXPECT_EQ(Fmt::Format("{:d}", 'A'), "65");
    EXPECT_EQ(Fmt::Format("{:#x}", 'A'), "0x41");

    EXPECT_EQ(Fmt::Format("{}", true), "true");
    EXPECT_EQ(Fmt::Format("{}", false), "false");
    EXPECT_EQ(Fmt::Format("{:s}", true), "true");
    EXPECT_EQ(Fmt::Format("{:>6}", false), " false");
    EXPECT_EQ(Fmt::Format("{:d}", true), "1");
    EXPECT_EQ(Fmt::Format("{:#x}", true), "0x1");
}


TEST(Format, Pointers)
{
    EXPECT_EQ(Fmt::Format("{}", nullptr), "0x0");
    EXPECT_EQ(Fmt::Format("{}", reinterpret_cast<const void*>(0xabc)), "0xabc");
    EXPECT_EQ(Fmt::Format("{:P}", reinterpret_cast<void*>(0xabc)), "0XABC");
    EXPECT_EQ(Fmt::Format("{:010}", reinterpret_cast<void*>(0xabc)), "0x00000abc");
    EXPECT_EQ(Fmt::Format("{:>7}", reinterpret_cast<int*>(0xabc)), "  0xabc");

    int value = 0;
    const int* pointer = &value;
    EXPECT_EQ(Fmt::Format("{}", pointer), Fmt::Format("{:#x}", reinterpret_cast<uintptr_t>(pointer)));
}


TEST(Format, CustomFormatters)
{
    EXPECT_EQ(Fmt::Format("{}", Point{ 1.5f, -2.0f }), "(1.5, -2)");
    EXPECT_EQ(Fmt::Format("{:.1f}", Point{ 1.5f, -2.0f }), "(1.5, -2.0)");
    EXPECT_EQ(Fmt::Format("{:>4}", Point{ 1.0f, 2.0f }), "(   1,    2)");
    EXPECT_EQ(Fmt::Format("{}", Counter{ 7 }), "Counter=7");
}


TEST(Format, OutputBuffers)
{
    festd::string appended = "x=";
    Fmt::FormatTo(appended, "{}", 5);
    EXPECT_EQ(appended, "x=5");

    Fmt::FormatTo(appended, ", y={:>40}", "loooooooooooooooong");
    EXPECT_EQ(appended, "x=5, y=                     loooooooooooooooong");

    EXPECT_EQ(Fmt::Format("{:>1000}", "a").size(), 1000);

    festd::inline_string inlineString;
    Fmt::FormatTo(inlineString, "{:-<300}", "");
    EXPECT_EQ(inlineString, festd::string(300, '-'));

    AppendOnlyBuffer appendOnly;
    Fmt::FormatTo(appendOnly, "{}:{:.>600}", "begin", "end");
    EXPECT_EQ(appendOnly.m_data, Fmt::Format("{}:{:.>600}", "begin", "end"));
    EXPECT_GT(appendOnly.m_appendCount, 1);

    AppendOnlyBuffer empty;
    Fmt::FormatTo(empty, "");
    EXPECT_EQ(empty.m_appendCount, 0);

    EXPECT_EQ(Fmt::FixedFormatSized<8>("{}{}", 1234, 5678), "12345678");
    EXPECT_EQ(Fmt::FormatName("name_{}", 1), Env::Name{ "name_1" });
}


TEST(FormatDeathTest, InvalidFormatStrings)
{
    EXPECT_DEATH(Fmt::Format("{"), "");
    EXPECT_DEATH(Fmt::Format("}"), "");
    EXPECT_DEATH(Fmt::Format("{} {0}", 1, 2), "");
    EXPECT_DEATH(Fmt::Format("{0} {}", 1, 2), "");
    EXPECT_DEATH(Fmt::Format("{}"), "");
    EXPECT_DEATH(Fmt::Format("{2}", 1), "");
    EXPECT_DEATH(Fmt::Format("{:", 1), "");
    EXPECT_DEATH(Fmt::Format("{x}", 1), "");
    EXPECT_DEATH(Fmt::Format("{:{<5}", 1), "");
    EXPECT_DEATH(Fmt::Format("{:.}", 1.0), "");
    EXPECT_DEATH(Fmt::Format("{:L}", 1), "");
}


TEST(FormatDeathTest, UnsupportedSpecs)
{
    EXPECT_DEATH(Fmt::Format("{:d}", "str"), "");
    EXPECT_DEATH(Fmt::Format("{:+}", "str"), "");
    EXPECT_DEATH(Fmt::Format("{:#}", "str"), "");
    EXPECT_DEATH(Fmt::Format("{:.2}", 5), "");
    EXPECT_DEATH(Fmt::Format("{:s}", 5), "");
    EXPECT_DEATH(Fmt::Format("{:+c}", 65), "");
    EXPECT_DEATH(Fmt::Format("{:+}", 'a'), "");
    EXPECT_DEATH(Fmt::Format("{:x}", 1.0), "");
    EXPECT_DEATH(Fmt::Format("{:+}", nullptr), "");
    EXPECT_DEATH(Fmt::Format("{:x}", Counter{}), "");
    EXPECT_DEATH(Fmt::Format("{:{}}", 1, "width"), "");
    EXPECT_DEATH(Fmt::Format("{:{}}", 1, -1), "");
    EXPECT_DEATH(Fmt::FixedFormatSized<4>("{}", "too long"), "");
}
