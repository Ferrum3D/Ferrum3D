#include <Core/IO/BaseIO.h>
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
    EXPECT_EQ(v.parent_path(), "C:/Foo");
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
    EXPECT_EQ(v.parent_path(), "C:/Foo");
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
    EXPECT_EQ(collect("//server/share/Foo"), (festd::vector<festd::string>{ "//server/share/Foo", "//server/share" }));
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


TEST(Path, EmptyAndAliasedJoins)
{
    IO::Path path;
    path /= "mesh.gltf";
    EXPECT_EQ(path, "mesh.gltf");
    EXPECT_EQ(IO::Path{} / "C:/Foo", "C:/Foo");
    EXPECT_EQ(path / "", path);
    EXPECT_EQ(path / "\\Root", "\\Root");
    EXPECT_TRUE((IO::Path{ "Ignored", 0 }).empty());

    path /= path;
    EXPECT_EQ(path, "mesh.gltf/mesh.gltf");

    path.assign(126u, 'a');
    path /= path.filename();
    ASSERT_EQ(path.size(), 253u);
    EXPECT_EQ(path.byte_at(126), '/');
    EXPECT_EQ(path.filename().size(), 126u);
    EXPECT_EQ(path.parent_path(), path.filename());
}


TEST(Path, Normalize)
{
    const auto check = [](const festd::string_view input, const festd::string_view expected) {
        const IO::Path normalized = IO::NormalizePath(input);
        EXPECT_EQ(normalized, expected) << input.data();
        EXPECT_EQ(IO::NormalizePath(normalized), normalized) << input.data();
    };

    check("", "");
    check(".", "");
    check("Foo/..", "");
    check("../Foo", "../Foo");
    check("Foo/../../Bar", "../Bar");
    check("../../Foo/../Bar", "../../Bar");
    check("/Foo/../Bar", "/Bar");
    check("/../../Foo", "/Foo");
    check("C:/Foo/..", "C:/");
    check("C:/../Foo", "C:/Foo");
    check("C:\\", "C:/");
    check("C:Foo/../Bar", "C:Bar");
    check("Foo///Bar\\./Baz///", "Foo/Bar/Baz");
    check("\\\\server\\share\\Foo\\..\\..\\File", "//server/share/File");
    check("//server/share/..", "//server/share");
    check("///Foo", "/Foo");
}


TEST(Path, Resolve)
{
    EXPECT_TRUE(IO::IsAbsolutePath("\\Root"));
    EXPECT_TRUE(IO::IsAbsolutePath("/Root"));
    EXPECT_FALSE(IO::IsAbsolutePath("C:File"));
    EXPECT_TRUE(IO::Path{ "C:File" }.is_relative());
    EXPECT_EQ(IO::ResolvePath("C:/Foo", "c:File"), "C:/Foo/File");
    EXPECT_TRUE(IO::ResolvePath("C:/Foo", "D:File").empty());
    EXPECT_EQ(IO::ResolvePath("C:/Foo", "../File"), "C:/File");
    EXPECT_EQ(IO::ResolvePath("C:/Foo", "D:/File"), "D:/File");
    EXPECT_EQ(IO::ResolvePath("", "Assets"), "Assets");
    EXPECT_EQ(IO::GetAbsolutePath("C:/Foo/../Bar"), "C:/Bar");
}


TEST(PathView, Parent)
{
    EXPECT_EQ(IO::GetParentPath("Foo/Bar.txt"), "Foo");
    EXPECT_EQ(IO::GetParentPath("Foo///Bar/"), "Foo");
    EXPECT_EQ(IO::GetParentPath("Foo"), "");
    EXPECT_EQ(IO::GetParentPath(""), "");
    EXPECT_EQ(IO::GetParentPath("C:/Foo"), "C:/");
    EXPECT_EQ(IO::GetParentPath("C:/"), "C:/");
    EXPECT_EQ(IO::GetParentPath("C:///Foo"), "C:/");
    EXPECT_EQ(IO::GetParentPath("/"), "/");
    EXPECT_EQ(IO::GetParentPath("//server/share/"), "//server/share");
    EXPECT_EQ(IO::GetParentPath("//server/share/Foo"), "//server/share");

    const IO::Path path = "C:\\Foo\\Bar\\File.txt";
    EXPECT_EQ(path.parent_path().parent_path(), "C:\\Foo");
    EXPECT_EQ(path.parent_path().filename(), "Bar");
}


TEST(PathView, Decomposition)
{
    static_assert(sizeof(IO::PathView) == sizeof(festd::string_view));
    static_assert(!std::is_constructible_v<IO::PathView, IO::Path&&>);

    IO::PathView empty;
    EXPECT_TRUE(empty.empty());
    EXPECT_FALSE(empty.has_filename());
    EXPECT_FALSE(empty.has_root_path());
    EXPECT_FALSE(empty.has_stem());
    EXPECT_FALSE(empty.has_extension());
    EXPECT_TRUE(IO::PathView{ "abc.xy" }.has_stem());
    EXPECT_FALSE(IO::PathView{ "C:" }.has_filename());
    EXPECT_FALSE(IO::PathView{ "//server" }.has_filename());
    EXPECT_EQ(IO::GetFilename("C:File"), "File");
    EXPECT_EQ(IO::GetStem(".."), "..");
    EXPECT_EQ(IO::GetExtension(".."), "");
    EXPECT_EQ(IO::GetStem("."), ".");
    EXPECT_EQ(IO::GetExtension(".profile"), "");
    EXPECT_EQ(IO::GetExtension(".config.json"), ".json");

    IO::Path path;
    path.assign(1024, 'a');
    path.append(".");
    path.append(1024, 'b');
    EXPECT_EQ(path.stem().size(), 1024u);
    EXPECT_EQ(path.extension().size(), 1025u);
    EXPECT_TRUE(path.parent_path().empty());
}


TEST(Path, Mutations)
{
    IO::Path path = "mesh.gltf";
    path.replace_extension(".asset");
    EXPECT_EQ(path, "mesh.asset");
    path.replace_extension("dds");
    EXPECT_EQ(path, "mesh.dds");
    path.remove_extension();
    EXPECT_EQ(path, "mesh");
    path.replace_filename(".hidden");
    path.replace_extension("txt");
    EXPECT_EQ(path, ".hidden.txt");

    path = "C:/Folder/File.txt";
    path.replace_filename(path.stem());
    EXPECT_EQ(path, "C:/Folder/File");
    path.remove_filename();
    EXPECT_EQ(path, "C:/Folder/");
    path.remove_trailing_separators();
    EXPECT_EQ(path, "C:/Folder");
    path.remove_filename();
    path.remove_trailing_separators();
    EXPECT_EQ(path, "C:/");
}


TEST(Path, ComponentsAndContainment)
{
    const IO::Path path = "C:/Foo//Bar\\../File/";
    festd::vector<festd::string_view> components;
    for (const festd::string_view component : path.components())
        components.push_back(component);

    EXPECT_EQ(components, (festd::vector<festd::string_view>{ "Foo", "Bar", "..", "File" }));

    festd::string_view relative;
    EXPECT_TRUE(IO::TryGetRelativePath("C:/D\xc3\xa9p\xc3\xb4t/Models/Chair.gltf", "C:/D\xc3\xa9p\xc3\xb4t", relative));
    EXPECT_EQ(relative, "Models/Chair.gltf");
    EXPECT_TRUE(IO::TryGetRelativePath("C:/Foo", "C:/", relative));
    EXPECT_EQ(relative, "Foo");
    EXPECT_TRUE(IO::IsDescendantOf("C:/Assets/Model", "C:\\Assets\\"));
    EXPECT_TRUE(IO::IsSameOrDescendantOf("C:/Assets", "C:/Assets/"));
    EXPECT_FALSE(IO::IsDescendantOf("C:/Assets", "C:/Assets/"));
    EXPECT_FALSE(IO::IsDescendantOf("C:/AssetsBackup", "C:/Assets"));
    EXPECT_FALSE(IO::IsDescendantOf("C:/Assets/../Other", "C:/Assets"));
    EXPECT_FALSE(IO::IsDescendantOf("C:/Assets", ""));
    EXPECT_FALSE(IO::IsDescendantOf("//server/share", "/"));
    EXPECT_TRUE(IO::IsSamePath("C:/Assets/", "c:\\assets", IO::PathComparison::kCaseInsensitiveASCII));
    EXPECT_FALSE(IO::IsSamePath("C:/Assets", "C:/assets", IO::PathComparison::kExact));
    EXPECT_FALSE(IO::IsSamePath("C:/Assets", "C:/Assets/Child"));
    EXPECT_FALSE(IO::IsDescendantOf("C:/Assets/File", "C:/assets", IO::PathComparison::kExact));
    EXPECT_TRUE(IO::IsDescendantOf("C:/Assets/File", "C:/assets", IO::PathComparison::kCaseInsensitiveASCII));
}


TEST(Path, CreateParent)
{
    EXPECT_EQ(IO::Directory::CreateParent("bare.asset"), IO::ResultCode::kSuccess);

    const IO::Path executable = IO::Directory::GetExecutableDirectory() / "FeCoreTests.exe";
    ASSERT_TRUE(IO::File::Exists(executable));
    EXPECT_EQ(IO::Directory::Create(executable), IO::ResultCode::kFileExists);
}
