#pragma once
#include <Core/Base/Base.h>
#include <charconv>
#include <festd/string.h>

namespace FE::GameSample
{
    //! Parses comma-separated floats, e.g. "1.5,2,-3".
    template<uint32_t TCount>
    bool ParseFloats(const festd::string_view text, float (&values)[TCount])
    {
        const char* current = text.data();
        const char* end = text.data() + text.size();
        for (uint32_t valueIndex = 0; valueIndex < TCount; ++valueIndex)
        {
            const auto [next, error] = std::from_chars(current, end, values[valueIndex]);
            if (error != std::errc{})
                return false;

            current = next;
            const bool isLast = valueIndex + 1 == TCount;
            if (isLast)
                return current == end;

            if (current == end || *current != ',')
                return false;

            ++current;
        }

        return true;
    }
} // namespace FE::GameSample
