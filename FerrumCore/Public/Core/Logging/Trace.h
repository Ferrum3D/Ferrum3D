#pragma once
#include <Core/Base/Assert.h>
#include <Core/Logging/Logger.h>

namespace FE::Trace::Internal
{
    template<class... TArgs>
    void AssertionReportFormatted(const Logger::LogFormatString fmt, TArgs&&... args)
    {
        const festd::fixed_string message = Fmt::FixedFormat(fmt.m_value, std::forward<TArgs>(args)...);
        AssertionReport(fmt.m_location, message.data(), message.size());
    }
} // namespace FE::Trace::Internal


//! @brief Check a condition in every build configuration and format the message with Fmt::Format on failure.
#define FE_AssertMsg(expression, ...)                                                                                            \
    do                                                                                                                           \
    {                                                                                                                            \
        if (!(expression))                                                                                                       \
        {                                                                                                                        \
            ::FE::Trace::Internal::AssertionReportFormatted(__VA_ARGS__);                                                        \
            FE_DebugBreak();                                                                                                     \
        }                                                                                                                        \
    }                                                                                                                            \
    while (0)


#if FE_DEBUG
//! @brief Same as FE_AssertMsg in debug builds, does nothing in other builds.
#    define FE_AssertMsgDebug(expression, ...) FE_AssertMsg(expression, __VA_ARGS__)
#else
#    define FE_AssertMsgDebug(expression, ...)                                                                                   \
        do                                                                                                                       \
        {                                                                                                                        \
        }                                                                                                                        \
        while (0)
#endif
