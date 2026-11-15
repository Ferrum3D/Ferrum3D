#pragma once
#include <Core/RTTI/ContainerShapes.h>
#include <Graphics/Scene/View.h>

namespace FE::Graphics
{
    struct PostProcessViewModule;
    struct PostProcessModule;


    struct FloatOverride final
    {
        FE_RTTI_Reflect("0B7A0DCB-55D4-4E40-AF8D-1BB274A8BB56");
        FE_RTTI_Serialize();

        bool m_override = false;
        float m_value = 0;

        void Blend(const FloatOverride& source, float weight);
    };


    struct BoolOverride final
    {
        FE_RTTI_Reflect("5AA3D209-77A9-45B1-85C5-145A13D67C26");
        FE_RTTI_Serialize();

        bool m_override = false;
        bool m_value = false;

        void Blend(const BoolOverride& source, float weight);
    };


    //! Authored values are cloned when a profile is copied; render modules own their effective settings.
    struct PostProcessSettings : Memory::RefCountedObjectBase
    {
        FE_RTTI("CDA91412-B0A6-412A-94E9-A3DBDB59A147");

        PostProcessSettings() = default;
        PostProcessSettings(const PostProcessSettings&) {}


        PostProcessSettings& operator=(const PostProcessSettings&)
        {
            return *this;
        }


        [[nodiscard]] virtual Rtti::TypeID GetModuleType() const = 0;
        [[nodiscard]] virtual Rc<PostProcessModule> CreateModule(PostProcessViewModule* parent) const = 0;
        [[nodiscard]] virtual Rc<PostProcessSettings> Clone() const = 0;
    };


    struct PostProcessProfile final
    {
        FE_RTTI_Reflect("38B0BCD0-2540-44C5-93ED-C9F816ABCB9A");
        FE_RTTI_Serialize();

        festd::vector<Rc<PostProcessSettings>> m_modules;

        PostProcessProfile() = default;
        PostProcessProfile(const PostProcessProfile& other);
        PostProcessProfile& operator=(const PostProcessProfile& other);
        PostProcessProfile(PostProcessProfile&&) noexcept = default;
        PostProcessProfile& operator=(PostProcessProfile&&) noexcept = default;

        template<class TSettings>
        TSettings& Add()
        {
            TSettings* settings = Memory::DefaultNew<TSettings>();
            m_modules.push_back(settings);
            return *settings;
        }
    };


    //! Ordered feature owned by one post-process stack. Features without settings cannot be overridden by volumes.
    //! Modules work on scene-linear pre-exposed color, before tonemapping.
    struct PostProcessModule : Memory::RefCountedObjectBase
    {
        FE_RTTI("FDA62DAB-1076-4695-8EBC-6C80A9220B0C");

        explicit PostProcessModule(PostProcessViewModule* parent);
        virtual void ResetSettings() {}


        virtual void BlendSettings(const PostProcessSettings&, float) {}


        virtual void BeginFrame(Core::FrameGraph&, Core::FrameGraphBlackboard&, ViewRenderSetup&) {}


        virtual void PrepareView(Core::FrameGraph&, Core::FrameGraphBlackboard&, ViewRenderSetup&) {}


        virtual void Update(Core::FrameGraphBlackboard&) {}


        //! Passes at render resolution on RendererViewData::m_mainColorTarget, accumulated by a temporal upscaler.
        virtual void AddPreUpscalePasses(Core::FrameGraph&, Core::FrameGraphBlackboard&) {}


        //! Passes at output resolution on RendererViewData::m_outputColorTarget.
        virtual void AddPostUpscalePasses(Core::FrameGraph&, Core::FrameGraphBlackboard&) {}

    protected:
        PostProcessViewModule* m_parent;
        View* m_view;
    };


    struct PostProcessViewModule final : public ViewModuleBase
    {
        FE_RTTI("2412574E-27BF-4251-94A1-C2B5E8E4F858");

        explicit PostProcessViewModule(View* view);

        [[nodiscard]] View* GetView() const
        {
            return m_view;
        }


        [[nodiscard]] PostProcessProfile& GetGlobalVolume()
        {
            return m_globalVolume;
        }


        [[nodiscard]] const PostProcessProfile& GetGlobalVolume() const
        {
            return m_globalVolume;
        }


        [[nodiscard]] festd::span<const Rc<PostProcessModule>> GetModules() const
        {
            return m_modules;
        }


        void SetGlobalVolume(const PostProcessProfile& profile);
        void ResolveSettings();
        void PrepareView(Core::FrameGraph& graph, Core::FrameGraphBlackboard& blackboard, ViewRenderSetup& setup) override;
        void Update(Core::FrameGraphBlackboard& blackboard) override;

        template<class TModule>
        TModule& Add()
        {
            FE_Assert(TryFind<TModule>() == nullptr);
            TModule* module = Memory::DefaultNew<TModule>(this);
            m_modules.push_back(module);
            return *module;
        }


        template<class TModule>
        [[nodiscard]] TModule* TryFind() const
        {
            for (const Rc<PostProcessModule>& module : m_modules)
            {
                if (TModule* typed = Rtti::Cast<TModule*>(module.Get()))
                    return typed;
            }

            return nullptr;
        }


        template<class TModule>
        [[nodiscard]] TModule& Find() const
        {
            TModule* module = TryFind<TModule>();
            FE_Assert(module);
            return *module;
        }


        template<class TModule>
        void Remove()
        {
            for (auto it = m_modules.begin(); it != m_modules.end(); ++it)
            {
                if (Rtti::Cast<TModule*>(it->Get()))
                {
                    m_modules.erase(it);
                    return;
                }
            }
        }

    private:
        void SynchronizeModules();
        void ApplyProfile(const PostProcessProfile& profile, float weight);
        void DoRelease() override;

        PostProcessProfile m_globalVolume;
        festd::vector<Rc<PostProcessModule>> m_modules;
        festd::vector<Rtti::TypeID> m_profileModuleTypes;
    };


    namespace PostProcess
    {
        //! Runs the post-process modules of the view on the lit scene color, before a view module upscales it.
        void AddPreUpscalePasses(Core::FrameGraph& graph, Core::FrameGraphBlackboard& blackboard);

        //! Runs the post-process modules of the view on the output color, after upscaling and before tonemapping.
        void AddPostUpscalePasses(Core::FrameGraph& graph, Core::FrameGraphBlackboard& blackboard);
    } // namespace PostProcess
} // namespace FE::Graphics
