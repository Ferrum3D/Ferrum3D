#pragma once
#include <Core/IO/AssetManager.h>
#include <Core/Threading/Thread.h>
#include <gtest/gtest.h>

namespace FE::IO::Tests
{
    struct SyntheticAsset
    {
        uint32_t m_value = 0;
        Link<SyntheticAsset> m_dependency;

        FE_RTTI("D734D82A-4790-41E9-B428-2D639BE4CF17");
        FE_RTTI_Reflect();
        FE_RTTI_Serialize();
    };


    //! Tick like an application frame loop until the predicate holds or a timeout expires.
    template<class TPredicate>
    bool TickUntil(TPredicate&& predicate)
    {
        for (uint32_t iteration = 0; iteration < 5000; ++iteration)
        {
            AssetManager::Tick();
            if (predicate())
                return true;

            Threading::Sleep(2);
        }

        return false;
    }


    template<class TPointer>
    AssetState WaitUntilLoaded(const TPointer& asset)
    {
        EXPECT_TRUE(TickUntil([&asset] {
            return asset.GetState() != AssetState::kLoading;
        }));
        return asset.GetState();
    }
} // namespace FE::IO::Tests
