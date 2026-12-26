#include <Core/Math/Rect.h>
#include <gtest/gtest.h>

using namespace FE;

TEST(Rect, IntersectReturnsCommonPart)
{
    const RectInt result = Math::Intersect(RectInt{ 0, 0, 10, 10 }, RectInt{ 4, 6, 20, 8 });
    EXPECT_EQ(result.left, 4);
    EXPECT_EQ(result.top, 6);
    EXPECT_EQ(result.right, 10);
    EXPECT_EQ(result.bottom, 8);
}


TEST(Rect, IntersectOfSeparateRectsIsEmpty)
{
    const RectInt rect{ 10, 10, 20, 20 };
    for (const RectInt other : { RectInt{ 30, 10, 40, 20 }, RectInt{ 10, 30, 20, 40 }, RectInt{ 20, 10, 30, 20 } })
    {
        const RectInt result = Math::Intersect(rect, other);
        EXPECT_EQ(result.left, 0);
        EXPECT_EQ(result.top, 0);
        EXPECT_EQ(result.right, 0);
        EXPECT_EQ(result.bottom, 0);
    }
}


TEST(Rect, InflateMovesEverySide)
{
    const RectInt result = Math::Inflate(RectInt{ 10, 20, 30, 40 }, Vector2Int{ 1, 2 });
    EXPECT_EQ(result.left, 9);
    EXPECT_EQ(result.top, 18);
    EXPECT_EQ(result.right, 31);
    EXPECT_EQ(result.bottom, 42);
}
