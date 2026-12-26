#include <Core/Strings/Utils.h>
#include <gtest/gtest.h>

using namespace FE;

TEST(StringUtils, SplitWithoutLimit)
{
    const auto tokens = Str::Split("a,,b,", ',');
    ASSERT_EQ(tokens.size(), 3);
    EXPECT_EQ(tokens[0], "a");
    EXPECT_EQ(tokens[1], "");
    EXPECT_EQ(tokens[2], "b");
}


TEST(StringUtils, SplitKeepsTheRestInTheLastToken)
{
    const auto tokens = Str::Split("a,b,c,d", ',', 2);
    ASSERT_EQ(tokens.size(), 2);
    EXPECT_EQ(tokens[0], "a");
    EXPECT_EQ(tokens[1], "b,c,d");

    const auto single = Str::Split("a,b", ',', 1);
    ASSERT_EQ(single.size(), 1);
    EXPECT_EQ(single[0], "a,b");

    EXPECT_EQ(Str::Split("a,b", ',', 2).size(), 2);
    EXPECT_TRUE(Str::Split("a,b", ',', 0).empty());
}


TEST(StringUtils, SplitFixedDoesNotExceedItsCapacity)
{
    const auto tokens = Str::SplitFixed<3>("a;b;c;d;e", ';');
    ASSERT_EQ(tokens.size(), 3);
    EXPECT_EQ(tokens[0], "a");
    EXPECT_EQ(tokens[1], "b");
    EXPECT_EQ(tokens[2], "c;d;e");
}
