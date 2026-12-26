#include <Core/Base/PlatformInclude.h>
#include <Core/Env/LibraryLoader.h>
#include <gtest/gtest.h>

using namespace FE;

#if FE_PLATFORM_WINDOWS
TEST(LibraryLoader, LoadReleasesThePreviousLibrary)
{
    // Any system library that nothing else in this process uses.
    if (GetModuleHandleW(L"msimg32.dll") != nullptr)
        GTEST_SKIP() << "The library is already loaded";

    {
        LibraryLoader loader;
        ASSERT_TRUE(loader.Load("msimg32.dll"));
        ASSERT_TRUE(loader.Load("msimg32.dll"));
        EXPECT_NE(GetModuleHandleW(L"msimg32.dll"), nullptr);
        EXPECT_NE(loader.FindFunction<void*>("AlphaBlend"), nullptr);
    }

    EXPECT_EQ(GetModuleHandleW(L"msimg32.dll"), nullptr);
}
#endif
