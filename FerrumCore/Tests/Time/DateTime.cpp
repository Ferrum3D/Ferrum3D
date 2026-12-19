#include <Core/Time/DateTime.h>
#include <Tests/Common/TestCommon.h>
#include <gtest/gtest.h>

using namespace FE;

TEST(DateTime, Basic)
{
    const auto time = DateTime<TZ::UTC>::FromUnixTime(1724774551);

    EXPECT_EQ(time.Year(), 2024);
    EXPECT_EQ(time.Month(), 7);
    EXPECT_EQ(time.Day(), 27);
    EXPECT_EQ(time.Hour(), 16);
    EXPECT_EQ(time.Minute(), 2);
    EXPECT_EQ(time.Second(), 31);
    EXPECT_EQ(time.DayOfWeek(), 2);
}

TEST(DateTime, Format)
{
    const auto time = DateTime<TZ::UTC>::FromUnixTime(1724774551);

    EXPECT_EQ(Fmt::Format("{}", time), "2024-08-27T16:02:31Z");
    EXPECT_EQ(Fmt::Format("{:%m/%d/%Y}", time), "08/27/2024");
    EXPECT_EQ(Fmt::Format("{:%A, %B %e, %Y}", time), "Tuesday, August 27, 2024");
    EXPECT_EQ(Fmt::Format("{:%a %b %h}", time), "Tue Aug Aug");
    EXPECT_EQ(Fmt::Format("{:%D %R}", time), "08/27/24 16:02");
    EXPECT_EQ(Fmt::Format("{:%I:%M %p}", time), "04:02 PM");
    EXPECT_EQ(Fmt::Format("{:%u %w}", time), "2 2");
    EXPECT_EQ(Fmt::Format("{:%%%t%n}", time), "%\t\n");
    EXPECT_EQ(Fmt::Format("{:at %T!}", time), "at 16:02:31!");

    const auto epoch = DateTime<TZ::UTC>::FromUnixTime(0);
    EXPECT_EQ(Fmt::Format("{}", epoch), "1970-01-01T00:00:00Z");
    EXPECT_EQ(Fmt::Format("{:%e %I %p %u %w}", epoch), " 1 12 AM 4 4");

    const auto local = TZ::Convert::To<TZ::Local>(time);
    EXPECT_EQ(Fmt::Format("{}", local), Fmt::Format("{:%FT%T}", local));
}


TEST(DateTime, FormatPadding)
{
    const auto time = DateTime<TZ::UTC>::FromUnixTime(1724774551);

    EXPECT_EQ(Fmt::Format("[{:>12%F}]", time), "[  2024-08-27]");
    EXPECT_EQ(Fmt::Format("[{:*^{}%R}]", time, 9), "[**16:02**]");
    EXPECT_EQ(Fmt::Format("[{:→<8%R}]", time), "[16:02→→→]");
    EXPECT_EQ(Fmt::Format("[{:3}]", time), "[2024-08-27T16:02:31Z]");

    // Longer than the stack buffer used to measure the width.
    EXPECT_EQ(Fmt::Format("{:>90%A %A %A %A %A %A %A %A %A %A}", time).size(), 90);

    const festd::fixed_string text = Fmt::FixedFormat("{:_<12%F}", time);
    EXPECT_EQ(text, "2024-08-27__");
}


TEST(TimeSpan, Format)
{
    EXPECT_EQ(Fmt::Format("{}", TimeSpan::FromSeconds(0)), "00:00:00");
    EXPECT_EQ(Fmt::Format("{}", TimeSpan::FromSeconds(3725)), "01:02:05");
    EXPECT_EQ(Fmt::Format("{}", TimeSpan::FromSeconds(93725)), "1.02:02:05");
    EXPECT_EQ(Fmt::Format("{}", TimeSpan::FromSeconds(-93725)), "-1.02:02:05");
    EXPECT_EQ(Fmt::Format("[{:>10}]", TimeSpan::FromSeconds(3725)), "[  01:02:05]");

    const TimeSpan span = TimeSpan::FromSeconds(93725);
    EXPECT_EQ(Fmt::Format("{:%T}", span), "26:02:05");
    EXPECT_EQ(Fmt::Format("{:%j %R}", span), "1 02:02");
    EXPECT_EQ(Fmt::Format("{:%M:%S}", span), "1562:05");
    EXPECT_EQ(Fmt::Format("{:%S}", span), "93725");
    EXPECT_EQ(Fmt::Format("{:%Q%q}", span), "93725s");
    EXPECT_EQ(Fmt::Format("{:%Q}", TimeSpan::FromSeconds(INT64_MIN)), "-9223372036854775808");
}


TEST(DateTimeDeathTest, InvalidPatterns)
{
    const auto time = DateTime<TZ::UTC>::FromUnixTime(0);
    EXPECT_DEATH(Fmt::Format("{:%Q}", time), "");
    EXPECT_DEATH(Fmt::Format("{:%}", time), "");
    EXPECT_DEATH(Fmt::Format("{:%Y{}", time), "");
    EXPECT_DEATH(Fmt::Format("{:%Y}", TimeSpan::FromSeconds(0)), "");
}


// TODO: implement daylight savings support, this case fails in summer
#if 0
TEST(DateTime, ConvertTimeZone)
{
    const auto timeZoneInfo = Platform::GetTimeZoneInfo();
    printf("Time zone: \"%s\" (%d bias)\n", timeZoneInfo.m_standardName.c_str(), timeZoneInfo.m_minuteBias);

    const DateTime<TZ::Local> localTime = DateTime<TZ::Local>::Now();
    const DateTime<TZ::UTC> utcTime = TZ::Convert::To<TZ::UTC>(localTime);

    const TimeSpan diff = utcTime - localTime;
    EXPECT_EQ(diff.TotalSeconds(), 0);
    EXPECT_TRUE(diff.Empty());

    const auto normalizeMinuteBias = [](int32_t minuteBias) {
        while (minuteBias < 0)
            minuteBias += 24 * 60;
        return minuteBias;
    };

    const uint32_t minuteDiff = utcTime.Minute() - localTime.Minute();
    const uint32_t hourDiff = utcTime.Hour() - localTime.Hour();
    EXPECT_EQ(normalizeMinuteBias(minuteDiff + hourDiff * 60), normalizeMinuteBias(timeZoneInfo.m_minuteBias));

    EXPECT_EQ(localTime, TZ::Convert::To<TZ::Local>(utcTime));
    EXPECT_EQ(utcTime, TZ::Convert::To<TZ::UTC>(localTime));
    EXPECT_EQ(utcTime, TZ::Convert::To<TZ::UTC>(utcTime));
    EXPECT_EQ(localTime, TZ::Convert::To<TZ::Local>(localTime));
}
#endif
