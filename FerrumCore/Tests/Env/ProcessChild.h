#pragma once
#include <Core/Base/Base.h>

namespace FE::Env::Tests
{
    //! First argument that makes the test executable run as a child process of the process tests.
    inline constexpr const char* kProcessChildFlag = "--process-test-child";


    //! @brief Run the child mode named by the arguments after kProcessChildFlag and return its exit code.
    int32_t RunProcessChild(int32_t argc, const char* const* argv);
} // namespace FE::Env::Tests
