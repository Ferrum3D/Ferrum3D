#pragma once
#include <Core/RTTI/EditorAttributes.h>
#include <Core/Utils/Icons.h>
#include <Framework/Entities/EntityComponentRegistry.h>
#include <Graphics/Features/Mesh/MeshSceneModule.h>

namespace FE::GameFramework
{
    struct DynamicTagComponent;
    struct PhysicsBodyComponent;
    struct WorldGraphicsSceneService;


    //! @brief Meshes are dynamic when their entity is tagged dynamic or carries a non-static physics body.
    [[nodiscard]] Graphics::MeshMobility GetMeshMobility(const DynamicTagComponent* tag, const PhysicsBodyComponent* body);


    //! @brief Authored mesh assets; copying and serialization exclude scene membership.
    struct FE_META(Framework::Component() + Editor::Icon(FE_ICON_MD_CUBE_OUTLINE)) MeshComponent final
    {
        //! @brief Hard model dependency whose mesh products supply geometry.
        IO::Link<Graphics::ModelAsset> m_model;
        //! @brief Hard material dependency shared by this model's instances.
        IO::Link<Graphics::MaterialInstanceAsset> m_material;

        //! @brief Scene batch owned until deactivation.
        FE_SKIP_SERIALIZING Graphics::MeshBatch* m_batch = nullptr;
        //! @brief Generation-checked scene instances; relocation transfers ownership.
        FE_SKIP_SERIALIZING festd::vector<Graphics::MeshHandle> m_handles;
        //! @brief Last submitted model identity.
        FE_SKIP_SERIALIZING IO::AssetID m_loadedModel = IO::AssetID::kNull;
        //! @brief Last submitted material identity.
        FE_SKIP_SERIALIZING IO::AssetID m_loadedMaterial = IO::AssetID::kNull;
        //! @brief Mobility of the scene batch, derived from the components of the same entity.
        FE_SKIP_SERIALIZING Graphics::MeshMobility m_mobility = Graphics::MeshMobility::kStatic;

        MeshComponent() = default;
        MeshComponent(IO::Link<Graphics::ModelAsset> model, IO::Link<Graphics::MaterialInstanceAsset> material);
        MeshComponent(const MeshComponent& other);
        MeshComponent(MeshComponent&&) noexcept = default;

        Framework::LifecycleResult Activate(Framework::ComponentContext& context);
        void Deactivate(Framework::ComponentContext& context);

        FE_RTTI_Reflect("73077BD1-7103-43F9-B94A-FFCC1DCE71F5");
        FE_RTTI_Serialize();
    };
} // namespace FE::GameFramework
