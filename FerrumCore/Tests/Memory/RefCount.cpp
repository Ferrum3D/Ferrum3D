#include <Core/Memory/RefCount.h>
#include <gtest/gtest.h>

using namespace FE;

namespace
{
    struct TestObject final : public Memory::RefCountedObjectBase
    {
    private:
        void DoRelease() override
        {
            Memory::DefaultDelete(this);
        }
    };
} // namespace


TEST(Rc, ComparesWithPointersOnBothSides)
{
    const Rc<TestObject> object = Memory::DefaultNew<TestObject>();
    const Rc<TestObject> other = Memory::DefaultNew<TestObject>();
    TestObject* pointer = object.Get();

    EXPECT_TRUE(operator==(pointer, object));
    EXPECT_FALSE(operator==(pointer, other));
    EXPECT_FALSE(operator!=(pointer, object));
    EXPECT_TRUE(operator!=(pointer, other));
    EXPECT_TRUE(object == pointer);
    EXPECT_FALSE(other == pointer);
}
