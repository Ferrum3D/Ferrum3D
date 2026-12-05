#pragma once
#include <Core/IO/Assets.h>

//! Meshes of Modules/Editor/Assets/source/Gizmos.glb. Each handle points along +X from the origin and has unit length.
namespace FE::Editor::GizmoAssets
{
    inline const IO::AssetID kTranslateArrow = Uuid::Parse("FECECA94-0D6D-454C-BC86-F66E5AB0A9C8");
    inline const IO::AssetID kRotateRing = Uuid::Parse("2B937EAD-D9FE-45B8-BFD6-BDF51385E513");
    inline const IO::AssetID kScaleHandle = Uuid::Parse("42B58EC4-25EC-4210-9532-B71EBA4ADCEC");
    inline const IO::AssetID kCenterSphere = Uuid::Parse("4CA93367-A5D6-4B3F-96E5-97825777C9D3");
    inline const IO::AssetID kCenterCube = Uuid::Parse("5EE326E4-AE40-4ABD-980C-27968C906531");
} // namespace FE::Editor::GizmoAssets
