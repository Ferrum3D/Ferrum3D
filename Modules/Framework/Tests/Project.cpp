#include <Core/IO/FileStream.h>
#include <Core/Math/UUID.h>
#include <Core/Strings/Format.h>
#include <Framework/Application/Project.h>
#include <gtest/gtest.h>

namespace FE::Framework::Tests
{
    namespace
    {
        struct ProjectFiles : testing::Test
        {
            IO::Path m_directory;

            void SetUp() override
            {
                m_directory = IO::Path(FE_ENTITY_ASSET_TEST_OUTPUT) / Fmt::Format("Project-{}", Uuid::Random());
            }

            [[nodiscard]] IO::Path WriteText(const char* name, const festd::string_view text) const
            {
                const IO::Path path = m_directory / name;
                EXPECT_TRUE(IO::WriteFileAtomically(path, [text](IO::FileStream& stream) {
                    return stream.WriteFromBuffer(text.data(), text.size()) == text.size();
                }));

                return path;
            }
        };
    } // namespace


    TEST_F(ProjectFiles, RoundTrip)
    {
        Project project;
        project.m_name = "Test Project";
        project.m_assetDirectory = "Assets";
        project.m_shaderDirectory = "Shaders";
        project.m_world = IO::AssetID("79EE682F-B456-42D4-9E39-34DB2B866205");

        const IO::Path path = m_directory / "project.json";
        ASSERT_TRUE(SaveProject(path, project));

        const auto loaded = LoadProject(path);
        ASSERT_TRUE(loaded.has_value()) << loaded.error().c_str();
        EXPECT_EQ(loaded->m_name, project.m_name);
        EXPECT_EQ(loaded->m_assetDirectory, project.m_assetDirectory);
        EXPECT_EQ(loaded->m_shaderDirectory, project.m_shaderDirectory);
        EXPECT_EQ(loaded->m_world, project.m_world);
    }


    TEST_F(ProjectFiles, ResolvesPathsAgainstTheProjectFile)
    {
        EXPECT_EQ(ResolveProjectPath("project.json", "Assets"), "Assets");

        const IO::Path path = m_directory / "Game/project.json";
        EXPECT_EQ(ResolveProjectPath(path, "Assets"), IO::NormalizePath(m_directory / "Game/Assets"));
        EXPECT_EQ(ResolveProjectPath(path, "../Shared/Assets"), IO::NormalizePath(m_directory / "Shared/Assets"));
        EXPECT_EQ(ResolveProjectPath(path, m_directory / "Elsewhere"), IO::NormalizePath(m_directory / "Elsewhere"));
    }


    TEST_F(ProjectFiles, ReportsWhyItCannotLoad)
    {
        EXPECT_FALSE(LoadProject(m_directory / "missing.json").has_value());

        const auto invalid = LoadProject(WriteText("invalid.json", "{\n  \"$type\": \n"));
        ASSERT_FALSE(invalid.has_value());
        EXPECT_EQ(festd::string_view{ invalid.error() }, "invalid JSON at line 3, column 1");

        constexpr festd::string_view kNameless = R"({ "$type": "5410B504-4343-4C2D-8F5C-F2BE7AD2375A", "$version": 0,
            "$schema": "0x0", "$value": { "m_assetDirectory": "Assets" } })";
        const auto nameless = LoadProject(WriteText("nameless.json", kNameless));
        ASSERT_FALSE(nameless.has_value());
        EXPECT_EQ(festd::string_view{ nameless.error() }, "the project has no name");

        constexpr festd::string_view kOtherType = R"({ "$type": "196D6B77-484F-429B-A74F-0E99C4F367B2", "$version": 0,
            "$schema": "0x0", "$value": {} })";
        const auto otherType = LoadProject(WriteText("other.json", kOtherType));
        ASSERT_FALSE(otherType.has_value());
        EXPECT_EQ(festd::string_view{ otherType.error() }, "not a project file");
    }


    TEST_F(ProjectFiles, ParsesEmbeddedContents)
    {
        constexpr festd::string_view kProject = R"({ "$type": "5410B504-4343-4C2D-8F5C-F2BE7AD2375A", "$version": 0,
            "$schema": "0x0", "$value": { "m_name": "Embedded", "m_assetDirectory": "Assets" } })";
        const auto project = ParseProject({ reinterpret_cast<const std::byte*>(kProject.data()), kProject.size() });
        ASSERT_TRUE(project.has_value()) << project.error().c_str();
        EXPECT_EQ(festd::string_view{ project->m_name }, "Embedded");
        EXPECT_EQ(project->m_assetDirectory, IO::Path{ "Assets" });

        constexpr festd::string_view kInvalid = "{";
        EXPECT_FALSE(ParseProject({ reinterpret_cast<const std::byte*>(kInvalid.data()), kInvalid.size() }).has_value());
    }
} // namespace FE::Framework::Tests
