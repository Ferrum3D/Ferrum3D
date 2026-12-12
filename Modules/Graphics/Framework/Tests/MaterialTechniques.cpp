#include <AssetBuilder/MaterialProcessor.h>
#include <Graphics/Assets/MaterialAssets.h>
#include <gtest/gtest.h>

using namespace FE;

namespace
{
    const Graphics::MaterialLibraryAsset& GetEngineMaterialLibrary()
    {
        static const Graphics::MaterialLibraryAsset library = [] {
            Graphics::MaterialLibraryAsset result;
            EXPECT_TRUE(
                AssetBuilder::LoadMaterialLibrary(IO::Path{ FE_GRAPHICS_TESTS_SHADER_DIRECTORY "/../Assets/MaterialLibrary" },
                                                  result));
            return result;
        }();

        return library;
    }


    festd::span<const std::byte> AsBytes(const festd::string_view source)
    {
        return festd::span{ reinterpret_cast<const std::byte*>(source.data()), source.size() };
    }


    bool Validate(const char* body)
    {
        const festd::string source =
            Fmt::Format("local Material = require('@engine/material')\nlocal m = Material.new('Test')\n{}\nreturn m", body);

        Graphics::MaterialAsset material;
        return AssetBuilder::CompileMaterial(IO::Path("Stage1.mat.luau"), AsBytes(source), GetEngineMaterialLibrary(), material);
    }
} // namespace


TEST(MaterialTechniques, ImportChecksOnlyTheSyntax)
{
    // Import runs without the library, so it accepts any script that parses.
    EXPECT_TRUE(AssetBuilder::ValidateMaterialSource(IO::Path("Stage1.mat.luau"), AsBytes("return require('@engine/material')")));
    EXPECT_FALSE(AssetBuilder::ValidateMaterialSource(IO::Path("Stage1.mat.luau"), AsBytes("return {")));
}


TEST(MaterialTechniques, LibraryHasTheEngineModules)
{
    const Graphics::MaterialLibraryAsset& library = GetEngineMaterialLibrary();
    ASSERT_EQ(library.m_modules.size(), 5);
    EXPECT_EQ(festd::string_view{ library.m_modules[0].m_name }, "material");
    EXPECT_EQ(festd::string_view{ library.m_modules[4].m_name }, "technique");
}


TEST(MaterialTechniques, ComputeRolesAndParameterFreePalette)
{
    EXPECT_TRUE(Validate(R"(
m:specInt('Palette', {0, 1}, 0)
m:technique('SurfaceEvaluate', function(t, ctx)
    t.computeShader = 'Evaluate.cs'
    t.shaderDefines['PALETTE'] = tostring(ctx:getInt('Palette'))
    return true
end)
m:technique('DeferredShade', function(t, ctx)
    t.computeShader = 'SimpleLit.cs'
    return true
end)
)"));
}


TEST(MaterialTechniques, RejectsGraphicsFieldsInComputeTechnique)
{
    EXPECT_FALSE(Validate(R"(
m:technique('SurfaceEvaluate', function(t, ctx)
    t.computeShader = 'Evaluate.cs'
    t.renderTargetFormats = {'R32_UINT'}
    return true
end)
)"));
}


TEST(MaterialTechniques, RejectsWrongRoleKindAndMissingShader)
{
    EXPECT_FALSE(Validate(R"(
m:technique('SurfaceEvaluate', function(t, ctx)
    t.kind = 'Graphics'
    t.meshShader = 'Mesh.ms'
    return true
end)
)"));
    EXPECT_FALSE(Validate(R"(
m:technique('DeferredShade', function(t, ctx)
    return true
end)
)"));
}


TEST(MaterialTechniques, IndependentTransparencyTargets)
{
    EXPECT_TRUE(Validate(R"(
local Pipeline = require('@engine/pipeline')
m:technique('ForwardTransparency', function(t, ctx)
    t.meshShader = 'Transparent.ms'
    t.pixelShader = 'Transparent.ps'
    t.renderTargetFormats = { 'R16G16B16A16_SFLOAT', 'R16_SFLOAT' }
    t.targetBlends = { Pipeline.BlendState.disabled(), Pipeline.BlendState.disabled() }
    return true
end)
)"));
    EXPECT_FALSE(Validate(R"(
local Pipeline = require('@engine/pipeline')
m:technique('ForwardTransparency', function(t, ctx)
    t.meshShader = 'Transparent.ms'
    t.pixelShader = 'Transparent.ps'
    t.renderTargetFormats = { 'R16G16B16A16_SFLOAT', 'R16_SFLOAT' }
    t.targetBlends = { Pipeline.BlendState.disabled() }
    return true
end)
)"));
}
