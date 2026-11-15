#include <Core/Base/BaseMath.h>
#include <Graphics/Core/FrameGraph/Blackboard.h>
#include <Graphics/Features/PostProcess/ColorGrading.h>

namespace FE::Graphics::ColorGrading
{
    void Settings::Blend(const Settings& source, const float weight)
    {
        m_saturation.Blend(source.m_saturation, weight);
    }


    Rtti::TypeID Settings::GetModuleType() const
    {
        return PostProcessModule::TypeID;
    }


    Rc<Graphics::PostProcessModule> Settings::CreateModule(PostProcessViewModule* parent) const
    {
        return Memory::DefaultNew<PostProcessModule>(parent);
    }


    Rc<PostProcessSettings> Settings::Clone() const
    {
        return Memory::DefaultNew<Settings>(*this);
    }


    PostProcessModule::PostProcessModule(PostProcessViewModule* parent)
        : Graphics::PostProcessModule(parent)
    {
    }


    void PostProcessModule::Update(Core::FrameGraphBlackboard& blackboard)
    {
        blackboard.Add<Output>().m_saturation = Math::Max(m_settings.m_saturation.m_value, 0.0f);
    }
} // namespace FE::Graphics::ColorGrading
