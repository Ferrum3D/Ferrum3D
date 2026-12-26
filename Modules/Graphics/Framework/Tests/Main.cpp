#include "Reflection.gen.h"
#include <Core/Env/Environment.h>
#include <Core/IO/BaseIO.h>
#include <Core/IO/Path.h>
#include <Core/Jobs/Jobs.h>
#include <Graphics/Core/ShaderSourceDirectory.h>
#include <gtest/gtest.h>

int main(int argc, char** argv)
{
    FE::CallLinkerAnchor_GraphicsTests();

    FE::Env::ApplicationInfo info;
    info.m_name = "FerrumGraphicsTests";
    FE::Env::Init(info, argc, const_cast<const char**>(argv));
    FE::Graphics::Core::AddShaderSourceDirectory(FE_GRAPHICS_TESTS_SHADER_DIRECTORY, "Shaders/Tests");
    FE::Graphics::Core::AddShaderSourceDirectory(FE_GRAPHICS_TESTS_SHADER_DIRECTORY "/../Shaders");
    FE::Graphics::Core::AddShaderSourceDirectory(FE_GRAPHICS_TESTS_SHADER_DIRECTORY "/../Shaders/ThirdParty/FidelityFX");
    testing::InitGoogleTest(&argc, argv);

    // Tests write temporary files to the working directory. GoogleTest has already resolved its own relative paths.
    const FE::IO::Path testDirectory = FE::IO::Directory::GetExecutableDirectory() / "TestFiles";
    FE_Verify(FE::IO::Directory::Create(testDirectory) == FE::IO::ResultCode::kSuccess);
    FE::IO::Directory::SetCurrentDirectory(testDirectory);

    int result = 0;
    FE::Jobs::DispatchMainThread([&result] {
        result = RUN_ALL_TESTS();
        FE::Jobs::StopJobSystem();
    });
    FE::Jobs::StartJobSystem();

    FE::Env::Shutdown();
    return result;
}
