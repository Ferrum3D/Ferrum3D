#pragma once
#include <Shaders/Base/Base.h>

FE_HOST_BEGIN_NAMESPACE(FE::Graphics)
    namespace Shading
    {
        // Keep the solar disc finite in both packed HDR and half-float color targets.
        FE_CONSTEXPR float kMaxStoredLuminance = 65000.0f;
    } // namespace Shading
FE_HOST_END_NAMESPACE
