#include <Graphics/Features/PostProcess/PostProcessVolumesSceneModule.h>
#include <cmath>

namespace FE::Graphics
{
    PostProcessVolumeBounds PostProcessVolume::CalculateBounds() const
    {
        PostProcessVolumeBounds bounds;
        Vector3 scale, shear;
        if (!Math::DecomposeTransform(Matrix3x4::ToMatrix4x4(m_world), bounds.m_center, bounds.m_rotation, scale, shear))
            return bounds;

        bounds.m_extent = Math::Abs(Vector3(m_halfExtent) * scale);
        bounds.m_isValid = true;
        return bounds;
    }


    float PostProcessVolume::GetInfluence(const Vector3 position) const
    {
        return GetInfluence(CalculateBounds(), position);
    }


    float PostProcessVolume::GetInfluence(const PostProcessVolumeBounds& bounds, const Vector3 position) const
    {
        if (!bounds.m_isValid)
            return 0;

        if (!std::isfinite(m_weight) || !std::isfinite(m_blendDistance) || !std::isfinite(m_priority))
            return 0;

        // Orthogonal box axes keep blend distance in world units, including nonuniform scale.
        const Vector3 local = Math::Rotate(position - bounds.m_center, Math::Conjugate(bounds.m_rotation));
        const Vector3 outside = Math::Max(Math::Abs(local) - bounds.m_extent, Vector3::kZero);
        const float distance = Math::Length(outside);
        if (!std::isfinite(distance))
            return 0;

        const float blend =
            m_blendDistance > 0 ? Math::Clamp(1 - distance / m_blendDistance, 0.0f, 1.0f) : (distance == 0 ? 1.0f : 0.0f);
        return Math::Clamp(m_weight, 0.0f, 1.0f) * blend;
    }


    PostProcessVolumeHandle PostProcessVolumesSceneModule::CreateVolume()
    {
        uint32_t index = 0;
        while (index < m_slots.size() && m_slots[index].m_active)
            ++index;

        if (index == m_slots.size())
            m_slots.emplace_back();

        Slot& slot = m_slots[index];
        slot.m_active = true;
        slot.m_volume = {};
        slot.m_bounds = slot.m_volume.CalculateBounds();
        return { index, slot.m_generation };
    }


    const PostProcessVolume* PostProcessVolumesSceneModule::FindVolume(const PostProcessVolumeHandle handle) const
    {
        if (handle.m_index >= m_slots.size())
            return nullptr;

        const Slot& slot = m_slots[handle.m_index];
        return slot.m_active && slot.m_generation == handle.m_generation ? &slot.m_volume : nullptr;
    }


    void PostProcessVolumesSceneModule::DestroyVolume(const PostProcessVolumeHandle handle)
    {
        if (!FindVolume(handle))
            return;

        Slot& slot = m_slots[handle.m_index];
        slot.m_active = false;
        slot.m_volume = {};
        ++slot.m_generation;
    }


    void PostProcessVolumesSceneModule::UpdateVolume(const PostProcessVolumeHandle handle, PostProcessVolume volume)
    {
        if (!FindVolume(handle))
            return;

        Slot& slot = m_slots[handle.m_index];
        slot.m_volume = std::move(volume);
        slot.m_bounds = slot.m_volume.CalculateBounds();
    }


    void PostProcessVolumesSceneModule::SetVolumeTransform(const PostProcessVolumeHandle handle, const Matrix3x4& world)
    {
        if (!FindVolume(handle))
            return;

        Slot& slot = m_slots[handle.m_index];
        slot.m_volume.m_world = world;
        slot.m_bounds = slot.m_volume.CalculateBounds();
    }


    void PostProcessVolumesSceneModule::Collect(const Vector3 position, Influences& influences) const
    {
        influences.clear();
        for (const Slot& slot : m_slots)
        {
            if (!slot.m_active)
                continue;

            const float weight = slot.m_volume.GetInfluence(slot.m_bounds, position);
            if (weight > 0)
                influences.push_back({ &slot.m_volume, weight });
        }

        // Stable insertion sort preserves slot order for ties without temporary heap storage.
        for (uint32_t index = 1; index < influences.size(); ++index)
        {
            const Influence value = influences[index];
            uint32_t destination = index;
            while (destination > 0 && influences[destination - 1].m_volume->m_priority > value.m_volume->m_priority)
            {
                influences[destination] = influences[destination - 1];
                --destination;
            }

            influences[destination] = value;
        }
    }
} // namespace FE::Graphics
