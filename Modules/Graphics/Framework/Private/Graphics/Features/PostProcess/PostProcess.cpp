#include <Graphics/Features/PostProcess/PostProcess.h>
#include <Graphics/Features/PostProcess/PostProcessVolumesSceneModule.h>
#include <cmath>

namespace FE::Graphics
{
    namespace
    {
        struct PassData final
        {
            festd::inline_vector<Rc<PostProcessModule>, 4> m_modules;
        };


        const PostProcessSettings* FindSettings(const PostProcessProfile& profile, const Rtti::TypeID moduleType)
        {
            for (const Rc<PostProcessSettings>& settings : profile.m_modules)
            {
                if (settings && settings->GetModuleType() == moduleType)
                    return settings.Get();
            }

            return nullptr;
        }


        bool HasSameTypes(const festd::span<const Rtti::TypeID> lhs, const festd::span<const Rtti::TypeID> rhs)
        {
            if (lhs.size() != rhs.size())
                return false;

            for (uint32_t index = 0; index < lhs.size(); ++index)
            {
                if (lhs[index] != rhs[index])
                    return false;
            }

            return true;
        }
    } // namespace


    void FloatOverride::Blend(const FloatOverride& source, const float weight)
    {
        if (source.m_override && std::isfinite(source.m_value))
            m_value += (source.m_value - m_value) * weight;
    }


    void BoolOverride::Blend(const BoolOverride& source, const float weight)
    {
        if (source.m_override && weight >= 0.5f)
            m_value = source.m_value;
    }


    PostProcessProfile::PostProcessProfile(const PostProcessProfile& other)
    {
        for (const Rc<PostProcessSettings>& settings : other.m_modules)
            m_modules.push_back(settings ? settings->Clone() : nullptr);
    }


    PostProcessProfile& PostProcessProfile::operator=(const PostProcessProfile& other)
    {
        if (this != &other)
        {
            PostProcessProfile copy(other);
            *this = std::move(copy);
        }

        return *this;
    }


    PostProcessModule::PostProcessModule(PostProcessViewModule* parent)
        : m_parent(parent)
        , m_view(parent->GetView())
    {
    }


    PostProcessViewModule::PostProcessViewModule(View* view)
        : ViewModuleBase(view)
    {
    }


    void PostProcessViewModule::SetGlobalVolume(const PostProcessProfile& profile)
    {
        m_globalVolume = profile;
        SynchronizeModules();
    }


    void PostProcessViewModule::SynchronizeModules()
    {
        // A profile may list a module type more than once; only the first entry decides its place in the stack.
        festd::inline_vector<Rtti::TypeID, 8> types;
        for (const Rc<PostProcessSettings>& settings : m_globalVolume.m_modules)
        {
            if (!settings)
                continue;

            const Rtti::TypeID id = settings->GetModuleType();
            if (festd::find(types, id) == types.end())
                types.push_back(id);
        }

        if (HasSameTypes(types, m_profileModuleTypes))
            return;

        festd::vector<Rc<PostProcessModule>> ordered;
        for (const Rtti::TypeID id : types)
        {
            const PostProcessSettings* settings = FindSettings(m_globalVolume, id);

            Rc<PostProcessModule> existing;
            for (const Rc<PostProcessModule>& module : m_modules)
            {
                if (module->RTTI_GetDynamicType().m_id == id)
                    existing = module;
            }

            ordered.push_back(existing ? existing : settings->CreateModule(this));
        }

        for (const Rc<PostProcessModule>& module : m_modules)
        {
            const Rtti::TypeID id = module->RTTI_GetDynamicType().m_id;
            if (festd::find(types, id) != types.end())
                continue;

            if (festd::find(m_profileModuleTypes, id) == m_profileModuleTypes.end())
                ordered.push_back(module);
        }

        m_modules = std::move(ordered);
        m_profileModuleTypes.clear();
        for (const Rtti::TypeID id : types)
            m_profileModuleTypes.push_back(id);
    }


    void PostProcessViewModule::ApplyProfile(const PostProcessProfile& profile, const float weight)
    {
        for (const Rc<PostProcessSettings>& settings : profile.m_modules)
        {
            if (!settings)
                continue;

            for (const Rc<PostProcessModule>& module : m_modules)
            {
                if (module->RTTI_GetDynamicType().m_id == settings->GetModuleType())
                    module->BlendSettings(*settings, weight);
            }
        }
    }


    void PostProcessViewModule::ResolveSettings()
    {
        SynchronizeModules();
        for (const Rc<PostProcessModule>& module : m_modules)
            module->ResetSettings();

        ApplyProfile(m_globalVolume, 1);
        const Scene* scene = m_view->GetScene();
        if (!scene)
            return;

        const auto* volumes = scene->GetModules().TryFind<PostProcessVolumesSceneModule>();
        if (!volumes || !scene->GetModules().IsActive<PostProcessVolumesSceneModule>())
            return;

        PostProcessVolumesSceneModule::Influences influences;
        volumes->Collect(m_view->GetCameraTransform().Translation(), influences);
        for (const auto& influence : influences)
            ApplyProfile(influence.m_volume->m_profile, influence.m_weight);
    }


    void PostProcessViewModule::PrepareView(Core::FrameGraph& graph, Core::FrameGraphBlackboard& blackboard,
                                            ViewRenderSetup& setup)
    {
        ResolveSettings();
        for (const Rc<PostProcessModule>& module : m_modules)
            module->BeginFrame(graph, blackboard, setup);

        for (const Rc<PostProcessModule>& module : m_modules)
            module->PrepareView(graph, blackboard, setup);
    }


    void PostProcessViewModule::Update(Core::FrameGraphBlackboard& blackboard)
    {
        PassData& data = blackboard.Add<PassData>();
        data.m_modules.assign(m_modules.begin(), m_modules.end());
        for (const Rc<PostProcessModule>& module : data.m_modules)
            module->Update(blackboard);
    }


    void PostProcess::AddPreUpscalePasses(Core::FrameGraph& graph, Core::FrameGraphBlackboard& blackboard)
    {
        const PassData* data = blackboard.TryGet<PassData>();
        if (data == nullptr)
            return;

        for (const Rc<PostProcessModule>& module : data->m_modules)
            module->AddPreUpscalePasses(graph, blackboard);
    }


    void PostProcess::AddPostUpscalePasses(Core::FrameGraph& graph, Core::FrameGraphBlackboard& blackboard)
    {
        const PassData* data = blackboard.TryGet<PassData>();
        if (data == nullptr)
            return;

        for (const Rc<PostProcessModule>& module : data->m_modules)
            module->AddPostUpscalePasses(graph, blackboard);
    }


    void PostProcessViewModule::DoRelease()
    {
        Memory::DefaultDelete(this);
    }
} // namespace FE::Graphics
