#include <Cli/CommandLineTypes.h>
#include <Core/Compression/Compression.h>
#include <Core/IO/FileStream.h>
#include <Core/Math/Aabb.h>
#include <Core/Math/Transform.h>
#include <Core/RTTI/Reflection.h>
#include <gtest/gtest.h>

using namespace FE;

TEST(RTTI, BuiltinTypes)
{
    const Rtti::Type& type = Rtti::GetType<uint32_t>();
    EXPECT_EQ(type.m_name, "uint32_t");
    EXPECT_EQ(type.m_qualifiedName, "uint32_t");
    EXPECT_EQ(type.m_id, Rtti::GetTypeID<uint32_t>());
    EXPECT_EQ(&type, Rtti::TypeRegistry::FindType(type.m_id));
    EXPECT_EQ(&type, Rtti::TypeRegistry::FindType("uint32_t"));

    EXPECT_EQ(type.m_size, sizeof(uint32_t));
    EXPECT_EQ(type.m_alignment, alignof(uint32_t));

    EXPECT_TRUE(type.m_fields.empty());
}

TEST(RTTI, MemberReflection)
{
    static_assert(!std::is_polymorphic_v<Aabb>);
    static_assert(std::is_trivial_v<Aabb>);
    static_assert(std::is_standard_layout_v<Aabb>);

    const Rtti::Type& type = Rtti::GetType<Aabb>();
    EXPECT_EQ(type.m_name, "Aabb");
    EXPECT_EQ(type.m_qualifiedName, "FE::Aabb");
    EXPECT_EQ(type.m_id, Aabb::TypeID);
    EXPECT_EQ(type.m_id, Rtti::GetTypeID<Aabb>());
    EXPECT_EQ(&type, Rtti::TypeRegistry::FindType(type.m_id));
    EXPECT_EQ(&type, Rtti::TypeRegistry::FindType("FE::Aabb"));
    EXPECT_EQ(type.m_size, sizeof(Aabb));
    EXPECT_EQ(type.m_alignment, alignof(Aabb));
}

TEST(RTTI, DynamicCast)
{
    IO::FileStream derived;
    IO::StreamBase* base0 = &derived;
    IO::BufferedStream* base1 = &derived;
    IO::IStream* base2 = &derived;

    EXPECT_EQ(Rtti::Cast<IO::StreamBase*>(base2), base0);
    EXPECT_EQ(Rtti::Cast<IO::FileStream*>(base2), &derived);
    EXPECT_EQ(Rtti::Cast<IO::FileStream*>(base0), base2);
    EXPECT_EQ(Rtti::Cast<IO::BufferedStream*>(base2), base1);

    EXPECT_EQ(Rtti::Cast<IO::IStream*>(&derived), base2);
    EXPECT_EQ(Rtti::Cast<IO::StreamBase*>(&derived), base0);
    EXPECT_EQ(Rtti::Cast<IO::IStream*>(base0), base2);
    EXPECT_EQ(Rtti::Cast<IO::IStream*>(base2), base2);
}

TEST(RTTI, Enum)
{
    const Rtti::Type& type = Rtti::GetType<Compression::Method>();
    EXPECT_EQ(type.m_name, "Method");
    EXPECT_EQ(type.m_qualifiedName, "FE::Compression::Method");
    EXPECT_EQ(type.m_id, Rtti::GetTypeID<Compression::Method>());
    EXPECT_EQ(&type, Rtti::TypeRegistry::FindType(type.m_id));
    EXPECT_EQ(&type, Rtti::TypeRegistry::FindType("FE::Compression::Method"));

    EXPECT_EQ(type.m_size, sizeof(Compression::Method));
    EXPECT_EQ(type.m_alignment, alignof(Compression::Method));

    EXPECT_EQ(type.m_enumNames[0], "kNone");
    EXPECT_EQ(type.m_enumNames[1], "kDeflate");
    EXPECT_EQ(type.m_enumNames[2], "kZstd");
    EXPECT_EQ(type.m_enumNames[3], "kInvalid");

    EXPECT_TRUE(type.m_enumDisplayNames[0].empty());
    EXPECT_EQ(type.m_enumDisplayNames[1], "Deflate");
    EXPECT_EQ(type.m_enumDisplayNames[2], "Zstd");
    EXPECT_EQ(type.m_enumDisplayNames[3], "Invalid");

    EXPECT_EQ(type.m_enumValues[0], festd::to_underlying(Compression::Method::kNone));
    EXPECT_EQ(type.m_enumValues[1], festd::to_underlying(Compression::Method::kDeflate));
    EXPECT_EQ(type.m_enumValues[2], festd::to_underlying(Compression::Method::kZstd));
    EXPECT_EQ(type.m_enumValues[3], festd::to_underlying(Compression::Method::kInvalid));

    EXPECT_TRUE(type.m_fields.empty());

    const Rtti::TypeID underlyingTypeID = festd::single(type.m_baseTypes);
    const Rtti::Type* underlyingType = Rtti::TypeRegistry::FindType(underlyingTypeID);
    EXPECT_NE(underlyingType, nullptr);

    EXPECT_EQ(underlyingType, &Rtti::GetType<std::underlying_type_t<Compression::Method>>());
    EXPECT_EQ(underlyingType->m_id, Rtti::GetTypeID<std::underlying_type_t<Compression::Method>>());
    EXPECT_EQ(underlyingType->m_size, type.m_size);
}

TEST(RTTI, Reflection)
{
    const Rtti::Type& type = Rtti::GetType<Transform>();
    EXPECT_EQ(type.m_name, "Transform");
    EXPECT_EQ(type.m_qualifiedName, "FE::Transform");
    EXPECT_EQ(type.m_id, Rtti::GetTypeID<Transform>());
    EXPECT_EQ(&type, Rtti::TypeRegistry::FindType(type.m_id));
    EXPECT_EQ(&type, Rtti::TypeRegistry::FindType("FE::Transform"));

    EXPECT_EQ(type.m_fields[0].m_name, "m_translationScale");
    EXPECT_EQ(type.m_fields[1].m_name, "m_rotation");

    EXPECT_EQ(type.m_fields[0].m_type, &Rtti::GetType<Vector4>());
    EXPECT_EQ(type.m_fields[1].m_type, &Rtti::GetType<Quaternion>());

    EXPECT_EQ(type.m_fields[0].m_size, sizeof(Vector4));
    EXPECT_EQ(type.m_fields[1].m_size, sizeof(Quaternion));

    EXPECT_EQ(type.m_fields[0].m_offset, offsetof(Transform, m_translationScale));
    EXPECT_EQ(type.m_fields[1].m_offset, offsetof(Transform, m_rotation));

    EXPECT_EQ(type.m_size, sizeof(Transform));
    EXPECT_EQ(type.m_alignment, alignof(Transform));

    Transform transform;
    type.m_fields[0].Set(&transform, Vector4(1.0f, 2.0f, 3.0f, 4.0f));
    type.m_fields[1].Set(&transform, Quaternion::RotationX(1.0f));

    EXPECT_EQ(transform.m_translationScale, Vector4(1.0f, 2.0f, 3.0f, 4.0f));
    EXPECT_EQ(transform.m_rotation, Quaternion::RotationX(1.0f));
}

TEST(RTTI, TypedAttributes)
{
    const Rtti::Type& type = Rtti::GetType<Cli::Tests::Build>();
    ASSERT_EQ(type.m_attributes.size(), 3);

    const Rtti::DisplayName* displayName = type.TryGetAttribute<Rtti::DisplayName>();
    ASSERT_NE(displayName, nullptr);
    EXPECT_EQ(displayName->m_name, "Build");

    const Cli::Parent* parent = type.TryGetAttribute<Cli::Parent>();
    ASSERT_NE(parent, nullptr);
    EXPECT_EQ(parent->m_type.Get(), Rtti::GetTypeID<Cli::Tests::TestParser>());

    ASSERT_EQ(type.m_fields.size(), 2);
    const Rtti::FieldInfo& assetField = type.m_fields[1];
    const Cli::ValueName* valueName = assetField.TryGetAttribute<Cli::ValueName>();
    ASSERT_NE(valueName, nullptr);
    EXPECT_EQ(valueName->m_value, "path");

    const Editor::Range* range = assetField.TryGetAttribute<Editor::Range>();
    ASSERT_NE(range, nullptr);
    EXPECT_EQ(range->m_min, 2.0);
    EXPECT_EQ(range->m_max, 3.0);
    EXPECT_EQ(type.m_fields[0].TryGetAttribute<Editor::Range>(), nullptr);
}

TEST(RTTI, TypeEnumeration)
{
    const Rtti::Type* transformType = nullptr;
    for (const Rtti::Type& type : Rtti::TypeRegistry::GetTypes())
    {
        if (type.m_id == Rtti::GetTypeID<Transform>())
            transformType = &type;
    }

    EXPECT_EQ(transformType, &Rtti::GetType<Transform>());
}

TEST(RTTI, DefaultConstruction)
{
    const Rtti::Type& type = Rtti::GetType<Cli::Tests::Build>();
    ASSERT_NE(type.m_defaultConstructor, nullptr);

    alignas(Cli::Tests::Build) std::byte storage[sizeof(Cli::Tests::Build)];
    type.m_defaultConstructor(storage);

    auto* command = reinterpret_cast<Cli::Tests::Build*>(storage);
    EXPECT_FALSE(command->m_help);
    EXPECT_FALSE(command->m_asset);
    command->~Build();
}
