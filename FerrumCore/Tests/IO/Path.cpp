#include <Core/IO/Path.h>
#include <Core/Logging/Trace.h>
#include <festd/vector.h>
#include <gtest/gtest.h>

using namespace FE;

TEST(Path, Combine)
{
    const IO::Path a = "C:/Foo";
    const IO::Path b = a / "Bar.txt";

    constexpr festd::string_view expected = "C:/Foo/Bar.txt";
    EXPECT_EQ(b, expected);
    EXPECT_EQ(IO::Path{ "C:/Foo/" } / "Bar.txt", expected);
    EXPECT_EQ(IO::Path{ "C:/Foo/" } / "Bar.txt", IO::Path{ expected });
    EXPECT_EQ(IO::Path{ "/" } / "Bar.txt", "/Bar.txt");

    // Combining with an absolute path
    EXPECT_EQ(IO::Path{ "C:/Foo/" } / "/Bar.txt", "/Bar.txt");
    EXPECT_EQ(IO::Path{ "C:/Foo/" } / "F:/Bar.txt", "F:/Bar.txt");
}

TEST(PathView, Basic)
{
    const IO::Path p = "C:/Foo/Bar.txt";
    const IO::PathView v{ p };

    EXPECT_TRUE(v.is_absolute());
    EXPECT_FALSE(v.is_relative());

    EXPECT_TRUE(v.has_root_name());
    EXPECT_TRUE(v.has_root_directory());
    EXPECT_TRUE(v.has_root_path());
    EXPECT_TRUE(v.has_relative_path());
    EXPECT_TRUE(v.has_filename());
    EXPECT_TRUE(v.has_stem());
    EXPECT_TRUE(v.has_extension());

    EXPECT_EQ(v.root_name(), "C:");
    EXPECT_EQ(v.root_directory(), "/");
    EXPECT_EQ(v.root_path(), "C:/");
    EXPECT_EQ(v.parent_directory(), "C:/Foo/");
    EXPECT_EQ(v.relative_path(), "Foo/Bar.txt");
    EXPECT_EQ(v.filename(), "Bar.txt");
    EXPECT_EQ(v.stem(), "Bar");
    EXPECT_EQ(v.extension(), ".txt");
}

TEST(PathView, FilenameStartingWithDot)
{
    const IO::Path p = "C:/Foo/.txt";
    const IO::PathView v{ p };

    EXPECT_FALSE(v.has_extension());
    EXPECT_TRUE(v.has_stem());

    EXPECT_EQ(v.root_name(), "C:");
    EXPECT_EQ(v.root_directory(), "/");
    EXPECT_EQ(v.root_path(), "C:/");
    EXPECT_EQ(v.parent_directory(), "C:/Foo/");
    EXPECT_EQ(v.relative_path(), "Foo/.txt");
    EXPECT_EQ(v.filename(), ".txt");
    EXPECT_EQ(v.stem(), ".txt");
    EXPECT_EQ(v.extension(), "");
}

TEST(PathView, RootPaths)
{
    EXPECT_EQ(IO::PathView{ "C:" }.root_path(), "C:");
    EXPECT_EQ(IO::PathView{ "C:/" }.root_path(), "C:/");
    EXPECT_EQ(IO::PathView{ "/" }.root_path(), "/");
    EXPECT_EQ(IO::PathView{ "foo.txt" }.root_path(), "");
    EXPECT_EQ(IO::PathView{ "/Foo/Bar" }.relative_path(), "Foo/Bar");
}

TEST(PathView, UNCRoot)
{
    const IO::PathView v{ "//server/share/File.txt" };
    EXPECT_TRUE(v.is_absolute());
    EXPECT_EQ(v.root_name(), "//server");
    EXPECT_EQ(v.root_directory(), "/");
    EXPECT_EQ(v.root_path(), "//server/");
    EXPECT_EQ(v.relative_path(), "share/File.txt");

    const IO::PathView backslashes{ "C:\\Foo" };
    EXPECT_EQ(backslashes.root_directory(), "\\");
    EXPECT_EQ(backslashes.root_path(), "C:\\");
}


TEST(PathView, Traverse)
{
    const auto collect = [](const festd::string_view path) {
        festd::vector<festd::string> result;
        IO::TraversePath(path, [&result](const festd::string_view directory) {
            result.push_back(directory);
            return true;
        });

        return result;
    };

    EXPECT_EQ(collect("C:/Foo/Bar////File.txt"),
              (festd::vector<festd::string>{ "C:/", "C:/Foo", "C:/Foo/Bar", "C:/Foo/Bar////File.txt" }));
    EXPECT_EQ(collect("/Foo/"), (festd::vector<festd::string>{ "/", "/Foo" }));
    EXPECT_EQ(collect("Foo/Bar"), (festd::vector<festd::string>{ "Foo", "Foo/Bar" }));
    EXPECT_TRUE(collect("").empty());

    uint32_t visitCount = 0;
    IO::TraversePath("C:/Foo/Bar", [&visitCount](const festd::string_view directory) {
        ++visitCount;
        return directory != "C:/Foo";
    });

    EXPECT_EQ(visitCount, 2);

    // Artifact payload sources are rejected when a visited directory leaves its parent.
    EXPECT_EQ(IO::PathView{ "Foo/.." }.filename(), "..");
    EXPECT_EQ(IO::PathView{ ".." }.filename(), "..");
}


TEST(PathView, TraverseUpwards)
{
    const auto collect = [](const festd::string_view path) {
        festd::vector<festd::string> result;
        IO::TraversePathUpwards(path, [&result](const festd::string_view directory) {
            result.push_back(directory);
            return true;
        });

        return result;
    };

    EXPECT_EQ(collect("C:/Foo//Bar/"), (festd::vector<festd::string>{ "C:/Foo//Bar", "C:/Foo", "C:/" }));
    EXPECT_EQ(collect("/Foo"), (festd::vector<festd::string>{ "/Foo", "/" }));
    EXPECT_EQ(collect("Foo/Bar"), (festd::vector<festd::string>{ "Foo/Bar", "Foo" }));
    EXPECT_TRUE(collect("").empty());

    uint32_t visitCount = 0;
    IO::TraversePathUpwards("C:/Foo/Bar", [&visitCount](const festd::string_view directory) {
        ++visitCount;
        return directory != "C:/Foo/Bar";
    });

    EXPECT_EQ(visitCount, 1);
}
