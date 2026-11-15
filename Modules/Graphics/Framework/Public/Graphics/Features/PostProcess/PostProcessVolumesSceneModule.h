#pragma once
#include <Graphics/Features/PostProcess/PostProcess.h>
#include <Graphics/Scene/Scene.h>

namespace FE::Graphics
{
    //! Oriented world-space box of a volume. The scene module caches it so views do not decompose the transform.
    struct PostProcessVolumeBounds final
    {
        Vector3 m_center = Vector3::kZero;
        Quaternion m_rotation = Quaternion::kIdentity;
        Vector3 m_extent = Vector3::kZero;
        bool m_isValid = false;
    };


    struct PostProcessVolume final
    {
        FE_RTTI_Reflect("6BBCC299-72A1-4FCC-8EAC-BF1F6804BC2F");
        FE_RTTI_Serialize();

        Matrix3x4 m_world = Matrix3x4::kIdentity;
        PackedVector3F m_halfExtent{ 1, 1, 1 };
        float m_priority = 0;
        float m_blendDistance = 1;
        float m_weight = 1;
        PostProcessProfile m_profile;

        [[nodiscard]] PostProcessVolumeBounds CalculateBounds() const;
        [[nodiscard]] float GetInfluence(const PostProcessVolumeBounds& bounds, Vector3 position) const;
        [[nodiscard]] float GetInfluence(Vector3 position) const;
    };


    struct PostProcessVolumeHandle final
    {
        uint32_t m_index = kInvalidIndex;
        uint32_t m_generation = 0;

        [[nodiscard]] bool IsValid() const
        {
            return m_index != kInvalidIndex;
        }
    };


    struct PostProcessVolumesSceneModule final : public SceneModuleBase
    {
        FE_RTTI("9A82D4EB-4A94-4C8C-B30D-E7054A7BF379");

        explicit PostProcessVolumesSceneModule(Scene* scene)
            : SceneModuleBase(scene)
        {
        }


        [[nodiscard]] PostProcessVolumeHandle CreateVolume();
        void DestroyVolume(PostProcessVolumeHandle handle);
        void UpdateVolume(PostProcessVolumeHandle handle, PostProcessVolume volume);
        void SetVolumeTransform(PostProcessVolumeHandle handle, const Matrix3x4& world);
        [[nodiscard]] const PostProcessVolume* FindVolume(PostProcessVolumeHandle handle) const;

        struct Influence final
        {
            const PostProcessVolume* m_volume;
            float m_weight;
        };

        using Influences = festd::inline_vector<Influence, 8>;

        void Collect(Vector3 position, Influences& influences) const;

    private:
        struct Slot final
        {
            PostProcessVolume m_volume;
            PostProcessVolumeBounds m_bounds;
            uint32_t m_generation = 1;
            bool m_active = false;
        };

        void DoRelease() override
        {
            Memory::DefaultDelete(this);
        }

        festd::vector<Slot> m_slots;
    };
} // namespace FE::Graphics
