#include <Core/Math/Transform.h>
#include <gtest/gtest.h>

using namespace FE;

namespace
{
    Quaternion MakeTestRotation()
    {
        return Math::Normalize(Quaternion::RotationX(Constants::kPI / 6.0f) * Quaternion::RotationY(-Constants::kPI / 4.0f)
                               * Quaternion::RotationZ(Constants::kPI / 3.0f));
    }


    void ExpectSameRotation(const Quaternion actual, const Quaternion expected)
    {
        EXPECT_TRUE(Math::CmpEqual(Matrix4x4::Rotation(actual), Matrix4x4::Rotation(expected), 1e-5f));
    }
} // namespace


TEST(Quaternion, MultiplicationPreservesIdentityAndComposesRotations)
{
    const Quaternion rotation = Math::Normalize(Quaternion{ 1, 2, 3, 4 });
    const Quaternion identity{ 0, 0, 0, 1 };
    ExpectSameRotation(identity * rotation, rotation);
    ExpectSameRotation(rotation * identity, rotation);
    ExpectSameRotation(rotation * Math::Conjugate(rotation), identity);

    const Quaternion yaw = Quaternion::RotationY(0.7f);
    const Quaternion pitch = Quaternion::RotationX(-0.3f);
    const Vector3 vector{ 1, 2, 3 };
    EXPECT_TRUE(Math::CmpEqual(Math::Rotate(vector, yaw * pitch), Math::Rotate(Math::Rotate(vector, pitch), yaw), 1e-5f));
}


TEST(Transform, ToMatrix)
{
    const Vector3 translation{ 1.5f, -2.0f, 3.25f };
    const Quaternion rotation = MakeTestRotation();
    constexpr float scaleValue = 2.5f;

    const Transform transform = Transform::Create(translation, rotation, scaleValue);
    const Matrix4x4 matrix = Transform::ToMatrix(transform);

    Matrix4x4 expected = Matrix4x4::Rotation(rotation);
    const Vector4 scale{ scaleValue };
    expected.m_rows[0] *= scale;
    expected.m_rows[1] *= scale;
    expected.m_rows[2] *= scale;
    expected.m_rows[3] = Vector4{ translation, 1.0f };

    EXPECT_TRUE(Math::CmpEqual(matrix, expected, 1e-5f));
}


TEST(Transform, FromMatrix)
{
    const Vector3 translation{ -4.0f, 5.5f, 1.25f };
    const Quaternion rotation = MakeTestRotation();
    constexpr float scaleValue = 3.0f;

    const Matrix4x4 matrix =
        Matrix4x4::Scale(Vector3{ scaleValue }) * Matrix4x4::Rotation(rotation) * Matrix4x4::Translation(translation);

    const Transform transform = Transform::FromMatrix(matrix);

    EXPECT_TRUE(Math::CmpEqual(transform.Translation(), translation));
    EXPECT_TRUE(Math::CmpEqual(transform.Scale(), scaleValue));
    ExpectSameRotation(transform.Rotation(), rotation);
}


TEST(Transform, RoundTripMatrixTransformMatrix)
{
    const Vector3 translation{ 2.0f, -3.0f, 4.5f };
    const Quaternion rotation = MakeTestRotation();
    constexpr float scaleValue = 1.75f;

    const Matrix4x4 source =
        Matrix4x4::Scale(Vector3{ scaleValue }) * Matrix4x4::Rotation(rotation) * Matrix4x4::Translation(translation);

    const Transform transform = Transform::FromMatrix(source);
    const Matrix4x4 rebuilt = Transform::ToMatrix(transform);

    EXPECT_TRUE(Math::CmpEqual(rebuilt, source, 1e-5f));
}


TEST(Transform, Invert)
{
    const Vector3 translation{ 2.0f, -3.0f, 4.5f };
    const Quaternion rotation = MakeTestRotation();
    constexpr float scaleValue = 1.75f;

    const Transform transform = Transform::Create(translation, rotation, scaleValue);
    const Transform inverse = Math::Invert(transform);

    const Matrix4x4 identity = Transform::ToMatrix(transform) * Transform::ToMatrix(inverse);
    EXPECT_TRUE(Math::CmpEqual(identity, Matrix4x4::kIdentity, 1e-5f));
    EXPECT_TRUE(Math::CmpEqual(inverse.Scale(), 1.0f / scaleValue));
}


TEST(Transform, DecomposeTransform)
{
    const Vector3 translation{ -1.0f, 2.5f, -3.75f };
    const Quaternion rotation = MakeTestRotation();
    const Vector3 scale{ 2.0f, 3.0f, 4.0f };
    const Matrix4x4 matrix = Matrix4x4::Scale(scale) * Matrix4x4::Rotation(rotation) * Matrix4x4::Translation(translation);

    Vector3 actualTranslation;
    Quaternion actualRotation;
    Vector3 actualScale;
    Vector3 actualShear;

    ASSERT_TRUE(Math::DecomposeTransform(matrix, actualTranslation, actualRotation, actualScale, actualShear));
    EXPECT_TRUE(Math::CmpEqual(actualTranslation, translation));
    EXPECT_TRUE(Math::CmpEqual(actualScale, scale, 1e-5f));
    EXPECT_TRUE(Math::CmpEqual(actualShear, Vector3::kZero, 1e-5f));
    ExpectSameRotation(actualRotation, rotation);
}


TEST(Quaternion, EulerAnglesRoundTrip)
{
    const Vector3 angles[] = {
        Vector3(0.3f, -1.2f, 2.5f),
        Vector3(-1.0f, 3.0f, -0.4f),
        Vector3(0.0f, 0.0f, 0.0f),
        Vector3(Constants::kPI / 2.0f, 0.7f, 0.0f),
        Vector3(-Constants::kPI / 2.0f, -0.2f, 0.0f),
    };

    for (const Vector3 expected : angles)
    {
        const Quaternion rotation = Math::FromEulerYXZ(expected);
        const Vector3 decoded = Math::ToEulerYXZ(rotation);
        ExpectSameRotation(Math::FromEulerYXZ(decoded), rotation);
    }

    // Each axis follows the engine's single-axis rotations.
    ExpectSameRotation(Math::FromEulerYXZ(Vector3(0.5f, 0, 0)), Quaternion::RotationX(0.5f));
    ExpectSameRotation(Math::FromEulerYXZ(Vector3(0, 0.5f, 0)), Quaternion::RotationY(0.5f));
    ExpectSameRotation(Math::FromEulerYXZ(Vector3(0, 0, 0.5f)), Quaternion::RotationZ(0.5f));
    EXPECT_NEAR(Math::ToEulerYXZ(Quaternion::RotationY(0.5f)).y, 0.5f, 1e-5f);
    EXPECT_NEAR(Math::ToEulerYXZ(Quaternion::RotationX(-0.25f)).x, -0.25f, 1e-5f);
}
