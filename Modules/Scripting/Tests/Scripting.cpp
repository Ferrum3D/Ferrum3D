#include <Core/IO/FileStream.h>
#include <Scripting/Marshal.h>
#include <Scripting/VM.h>
#include <ScriptingTestTypes.h>
#include <gtest/gtest.h>
#include <lua.h>
#include <lualib.h>

using namespace FE;
using namespace FE::Scripting;
using namespace FE::Scripting::Tests;

namespace
{
    festd::unique_ptr<VM> CreateVM(const EnvironmentKind kind = EnvironmentKind::kGameplay, const uint32_t timeout = 10000)
    {
        VMDesc desc;
        desc.m_kind = kind;
        desc.m_timeoutMilliseconds = timeout;
        return VM::Create(desc);
    }


    //! Run a chunk to completion on a fresh script and leave its first result on the main stack.
    bool Evaluate(VM& vm, const festd::string_view source, festd::string& error)
    {
        const ScriptID script = vm.Start("test", source, error);
        if (!script.IsValid())
            return false;

        const RunStatus status = vm.Resume(script, 0, error);
        if (status != RunStatus::kFinished)
        {
            vm.Release(script);
            return false;
        }

        lua_State* thread = vm.GetThread(script);
        if (lua_gettop(thread) == 0)
            lua_pushnil(thread);

        lua_xmove(thread, vm.GetState(), 1);
        vm.Release(script);
        return true;
    }


    ScriptRoot MakeRoot()
    {
        ScriptRoot root;
        root.m_enabled = true;
        root.m_signed = -42;
        root.m_small = 200;
        root.m_scale = 1.5f;
        root.m_precise = 0.125;
        root.m_blend = BlendMode::kMultiply;
        root.m_name = "Lamp";
        root.m_tag = Env::Name("Tagged");
        root.m_id = Uuid("2f4a9c1e-7b3d-4e8a-9c1f-5d6e7a8b9c01");
        root.m_offset = Vector3(1, 2, 3);
        root.m_rotation = Math::Normalize(Quaternion(0.1f, 0.2f, 0.3f, 0.9f));
        root.m_transform = Transform::Create(Vector3(4, 5, 6), Quaternion::kIdentity, 2.0f);
        root.m_fixed[0] = 7;
        root.m_fixed[2] = 9;
        root.m_numbers = { 1, 2, 3 };
        root.m_leaves.push_back(ScriptLeaf{ 5, "five" });
        root.m_choice = ScriptOther{ 0.75f };
        root.m_any.Emplace<ScriptLeaf>(ScriptLeaf{ 11, "any" });
        root.m_leaf = ScriptLeaf{ 3, "leaf" };
        root.m_runtimeValue = 99;
        return root;
    }
} // namespace


TEST(ScriptingMarshal, RoundTripsEveryShape)
{
    const auto vm = CreateVM();
    lua_State* state = vm->GetState();
    const ScriptRoot source = MakeRoot();
    const Rtti::Type& type = Rtti::GetType<ScriptRoot>();

    Push(state, type, &source);
    ScriptRoot result;
    festd::string error;
    ASSERT_TRUE(Read(state, -1, type, &result, error)) << error.c_str();
    lua_pop(state, 1);

    EXPECT_EQ(result.m_enabled, source.m_enabled);
    EXPECT_EQ(result.m_signed, source.m_signed);
    EXPECT_EQ(result.m_small, source.m_small);
    EXPECT_EQ(result.m_scale, source.m_scale);
    EXPECT_EQ(result.m_precise, source.m_precise);
    EXPECT_EQ(result.m_blend, source.m_blend);
    EXPECT_EQ(result.m_name, source.m_name);
    EXPECT_EQ(result.m_tag, source.m_tag);
    EXPECT_EQ(result.m_id, source.m_id);
    EXPECT_EQ(result.m_offset, source.m_offset);
    EXPECT_TRUE(Math::CmpEqual(result.m_rotation, source.m_rotation));
    EXPECT_EQ(result.m_transform, source.m_transform);
    EXPECT_EQ(result.m_fixed[0], 7);
    EXPECT_EQ(result.m_fixed[2], 9);
    EXPECT_EQ(result.m_numbers, source.m_numbers);
    ASSERT_EQ(result.m_leaves.size(), 1u);
    EXPECT_EQ(result.m_leaves[0].m_label, "five");
    ASSERT_TRUE(festd::holds_alternative<ScriptOther>(result.m_choice));
    EXPECT_EQ(festd::get<ScriptOther>(result.m_choice).m_weight, 0.75f);
    ASSERT_TRUE(result.m_any.Is<ScriptLeaf>());
    EXPECT_EQ(result.m_any.TryGet<ScriptLeaf>()->m_count, 11);
    EXPECT_EQ(result.m_leaf.m_label, "leaf");
    EXPECT_EQ(result.m_runtimeValue, 0) << "Transient fields are not exposed to scripts";
}


TEST(ScriptingMarshal, PushesEmptyStringsAndNames)
{
    const auto vm = CreateVM();
    lua_State* state = vm->GetState();
    const ScriptRoot source;
    Push(state, Rtti::GetType<ScriptRoot>(), &source);

    lua_getfield(state, -1, "tag");
    size_t length = 1;
    ASSERT_NE(lua_tolstring(state, -1, &length), nullptr);
    EXPECT_EQ(length, 0u);
    lua_pop(state, 2);
}


TEST(ScriptingMarshal, PushesScriptFriendlyValues)
{
    const auto vm = CreateVM();
    lua_State* state = vm->GetState();
    const ScriptRoot source = MakeRoot();
    Push(state, Rtti::GetType<ScriptRoot>(), &source);

    lua_getfield(state, -1, "blend");
    EXPECT_STREQ(lua_tostring(state, -1), "Multiply");
    lua_pop(state, 1);

    lua_getfield(state, -1, "offset");
    ASSERT_TRUE(lua_isvector(state, -1));
    EXPECT_EQ(lua_tovector(state, -1)[1], 2.0f);
    lua_pop(state, 1);

    lua_getfield(state, -1, "choice");
    lua_getfield(state, -1, "type");
    EXPECT_STREQ(lua_tostring(state, -1), "ScriptOther");
    lua_pop(state, 2);

    lua_getfield(state, -1, "runtimeValue");
    EXPECT_TRUE(lua_isnil(state, -1));
    lua_pop(state, 2);
}


TEST(ScriptingMarshal, TablesUpdateOnlyTheFieldsTheyName)
{
    const auto vm = CreateVM();
    festd::string error;
    ASSERT_TRUE(Evaluate(*vm,
                         R"(return {
        blend = "kReplace",
        offset = { y = 10 },
        rotation = vec(0, 90, 0),
        transform = { scale = 3 },
        leaves = { { count = 1 }, { label = "two" } },
        choice = { type = "ScriptLeaf", count = 4 },
        any = { type = "FE::Scripting::Tests::ScriptOther", weight = 2 },
    })",
                         error))
        << error.c_str();

    ScriptRoot result = MakeRoot();
    ASSERT_TRUE(Read(vm->GetState(), -1, Rtti::GetType<ScriptRoot>(), &result, error)) << error.c_str();
    EXPECT_EQ(result.m_name, "Lamp");
    EXPECT_EQ(result.m_blend, BlendMode::kReplace);
    EXPECT_EQ(result.m_offset, Vector3(1, 10, 3));
    EXPECT_NEAR(Math::ToEulerYXZ(result.m_rotation).y, Constants::kPI / 2, 1e-4f);
    EXPECT_EQ(result.m_transform.Translation(), Vector3(4, 5, 6));
    EXPECT_EQ(result.m_transform.Scale(), 3.0f);
    ASSERT_EQ(result.m_leaves.size(), 2u);
    EXPECT_EQ(result.m_leaves[0].m_count, 1);
    EXPECT_EQ(result.m_leaves[0].m_label, "five");
    EXPECT_EQ(result.m_leaves[1].m_label, "two");
    ASSERT_TRUE(festd::holds_alternative<ScriptLeaf>(result.m_choice));
    EXPECT_EQ(festd::get<ScriptLeaf>(result.m_choice).m_count, 4);
    ASSERT_TRUE(result.m_any.Is<ScriptOther>());
    EXPECT_EQ(result.m_any.TryGet<ScriptOther>()->m_weight, 2.0f);
}


TEST(ScriptingMarshal, AcceptsEnumNamesAndNumbers)
{
    const auto vm = CreateVM();
    lua_State* state = vm->GetState();
    const Rtti::Type& type = Rtti::GetType<BlendMode>();
    festd::string error;

    for (const char* name : { "Multiply", "kMultiply", "Times" })
    {
        BlendMode mode = BlendMode::kAdd;
        lua_pushstring(state, name);
        EXPECT_TRUE(Read(state, -1, type, &mode, error)) << name;
        EXPECT_EQ(mode, BlendMode::kMultiply) << name;
        lua_pop(state, 1);
    }

    BlendMode mode = BlendMode::kAdd;
    lua_pushnumber(state, 2);
    EXPECT_TRUE(Read(state, -1, type, &mode, error));
    EXPECT_EQ(mode, BlendMode::kReplace);
    lua_pop(state, 1);
}


TEST(ScriptingMarshal, ReportsThePathOfValuesThatDoNotConvert)
{
    const auto vm = CreateVM();
    festd::string error;
    ScriptRoot result;

    ASSERT_TRUE(Evaluate(*vm, "return { leaves = { {}, { count = 'many' } } }", error));
    EXPECT_FALSE(Read(vm->GetState(), -1, Rtti::GetType<ScriptRoot>(), &result, error));
    EXPECT_EQ(error, "leaves[2].count: expected number, got string");
    lua_pop(vm->GetState(), 1);

    ASSERT_TRUE(Evaluate(*vm, "return { small = 300 }", error));
    EXPECT_FALSE(Read(vm->GetState(), -1, Rtti::GetType<ScriptRoot>(), &result, error));
    EXPECT_TRUE(error.starts_with("small: 300 is out of range")) << error.c_str();
    lua_pop(vm->GetState(), 1);

    ASSERT_TRUE(Evaluate(*vm, "return { colour = 1 }", error));
    EXPECT_FALSE(Read(vm->GetState(), -1, Rtti::GetType<ScriptRoot>(), &result, error));
    EXPECT_TRUE(error.starts_with("ScriptRoot has no field 'colour'")) << error.c_str();
    lua_pop(vm->GetState(), 1);
}


TEST(ScriptingMarshal, FindsTypesByShortName)
{
    festd::string error;
    EXPECT_EQ(FindType("ScriptLeaf", error), &Rtti::GetType<ScriptLeaf>());
    EXPECT_EQ(FindType("FE::Scripting::Tests::ScriptLeaf", error), &Rtti::GetType<ScriptLeaf>());
    EXPECT_EQ(FindType("NoSuchScriptType", error), nullptr);
    EXPECT_EQ(error, "unknown type 'NoSuchScriptType'");

    char buffer[64];
    EXPECT_EQ(GetFieldName("m_castShadows", buffer), festd::ascii_view{ "castShadows" });
    EXPECT_EQ(GetFieldName("x", buffer), festd::ascii_view{ "x" });
}


TEST(ScriptingVM, QuaternionsAndEulerAngles)
{
    const auto vm = CreateVM();
    festd::string error;
    ASSERT_TRUE(Evaluate(*vm, "local q = euler(0, 90, 0) return (q * vec(0, 0, 1)).x", error)) << error.c_str();
    EXPECT_NEAR(lua_tonumber(vm->GetState(), -1), 1.0, 1e-5);
    lua_pop(vm->GetState(), 1);

    ASSERT_TRUE(Evaluate(*vm, "return euler(10, 20, 30):euler().y", error)) << error.c_str();
    EXPECT_NEAR(lua_tonumber(vm->GetState(), -1), 20.0, 1e-3);
    lua_pop(vm->GetState(), 1);

    ASSERT_TRUE(Evaluate(*vm, "return typeof(quat())", error)) << error.c_str();
    EXPECT_STREQ(lua_tostring(vm->GetState(), -1), "quat");
    lua_pop(vm->GetState(), 1);
}


TEST(ScriptingVM, ScriptGlobalsAreSandboxed)
{
    const auto vm = CreateVM();
    festd::string error;
    ASSERT_TRUE(Evaluate(*vm, "counter = 1 return counter", error)) << error.c_str();
    lua_pop(vm->GetState(), 1);

    ASSERT_TRUE(Evaluate(*vm, "return counter", error)) << error.c_str();
    EXPECT_TRUE(lua_isnil(vm->GetState(), -1)) << "Globals of one script are not visible to another";
    lua_pop(vm->GetState(), 1);

    EXPECT_FALSE(Evaluate(*vm, "math.pi = 3", error));
    EXPECT_NE(error.find("readonly"), error.end()) << error.c_str();
}


TEST(ScriptingVM, EnvironmentsShareGlobalsBetweenScripts)
{
    const auto vm = CreateVM();
    const EnvironmentID environment = vm->CreateEnvironment();
    festd::string error;

    const ScriptID first = vm->Start("first", "answer = 42", error, environment);
    ASSERT_EQ(vm->Resume(first, 0, error), RunStatus::kFinished) << error.c_str();
    vm->Release(first);

    const ScriptID second = vm->Start("second", "return answer", error, environment);
    ASSERT_EQ(vm->Resume(second, 0, error), RunStatus::kFinished) << error.c_str();
    EXPECT_EQ(lua_tonumber(vm->GetThread(second), -1), 42.0);
    vm->Release(second);
    vm->ReleaseEnvironment(environment);
}


TEST(ScriptingVM, GameplayScriptsHaveNoDevelopmentGlobals)
{
    const auto vm = CreateVM(EnvironmentKind::kGameplay);
    festd::string error;
    for (const char* name : { "entity", "component", "service", "selection", "undo", "redo", "sel", "transaction", "run" })
    {
        const festd::string source = Fmt::Format("return {} == nil", name);
        ASSERT_TRUE(Evaluate(*vm, source, error)) << error.c_str();
        EXPECT_TRUE(lua_toboolean(vm->GetState(), -1)) << name;
        lua_pop(vm->GetState(), 1);
    }

    ASSERT_TRUE(Evaluate(*vm, "return wait ~= nil and vec ~= nil and quat ~= nil", error));
    EXPECT_TRUE(lua_toboolean(vm->GetState(), -1));
    lua_pop(vm->GetState(), 1);
}


TEST(ScriptingVM, WaitYieldsUntilLaterTicks)
{
    struct Listener final : public ScriptListener
    {
        uint32_t m_resumes = 0;
        RunStatus m_lastStatus = RunStatus::kYielded;

        void OnAfterResume(ScriptID, const RunStatus status, festd::string_view) override
        {
            ++m_resumes;
            m_lastStatus = status;
        }
    };

    const auto vm = CreateVM();
    Listener listener;
    vm->SetListener(&listener);

    festd::string error;
    const ScriptID script = vm->Start("waiting", "wait() wait(2) return 1", error);
    ASSERT_EQ(vm->Resume(script, 0, error), RunStatus::kYielded);

    vm->Tick();
    EXPECT_EQ(listener.m_resumes, 2u);
    EXPECT_EQ(listener.m_lastStatus, RunStatus::kYielded);

    vm->Tick();
    EXPECT_EQ(listener.m_resumes, 2u) << "wait(2) skips one tick";

    vm->Tick();
    EXPECT_EQ(listener.m_resumes, 3u);
    EXPECT_EQ(listener.m_lastStatus, RunStatus::kFinished);
    EXPECT_FALSE(vm->IsAlive(script)) << "Tick releases scripts that finished";
}


TEST(ScriptingVM, WaitOnlyWorksInTheScriptThread)
{
    const auto vm = CreateVM();
    festd::string error;
    EXPECT_FALSE(Evaluate(*vm, "coroutine.wrap(function() wait() end)()", error));
    EXPECT_NE(error.find("main thread of a script"), error.end()) << error.c_str();

    const ScriptID script = vm->Start("blocked", "wait()", error);
    vm->SetYieldAllowed(script, false);
    EXPECT_EQ(vm->Resume(script, 0, error), RunStatus::kFailed);
    EXPECT_NE(error.find("inside a transaction"), error.end()) << error.c_str();
    vm->Release(script);
}


TEST(ScriptingVM, LongRunningScriptsTimeOut)
{
    const auto vm = CreateVM(EnvironmentKind::kGameplay, 50);
    festd::string error;
    EXPECT_FALSE(Evaluate(*vm, "while true do end", error));
    EXPECT_NE(error.find("ran too long"), error.end()) << error.c_str();

    EXPECT_FALSE(Evaluate(*vm, "while true do pcall(function() while true do end end) end", error))
        << "A protected call cannot catch the time limit";
    EXPECT_NE(error.find("ran too long"), error.end()) << error.c_str();

    ASSERT_TRUE(Evaluate(*vm, "return 5", error)) << "The VM stays usable after a timeout";
    lua_pop(vm->GetState(), 1);
}


TEST(ScriptingVM, ReportsCompileErrors)
{
    const auto vm = CreateVM();
    festd::string error;
    EXPECT_FALSE(vm->Start("broken", "return +", error).IsValid());
    EXPECT_NE(error.find("broken"), error.end()) << error.c_str();
}


TEST(ScriptingVM, RequiresModulesThroughAliases)
{
    const IO::Path directory = IO::GetAbsolutePath("ScriptingTests");
    IO::Directory::Create(directory);
    {
        const auto file = IO::FileStream::Open(directory / "shapes.luau", IO::OpenMode::kCreate);
        ASSERT_TRUE(file);
        constexpr festd::string_view kSource = "loads = (loads or 0) + 1 return { area = function(w, h) return w * h end }";
        (*file)->WriteFromBuffer(kSource.data(), kSource.size());
    }

    const ModuleAlias aliases[] = { { "project", directory } };
    VMDesc desc;
    desc.m_aliases = aliases;
    const auto vm = VM::Create(desc);

    festd::string error;
    ASSERT_TRUE(Evaluate(*vm,
                         "local a = require('@project/shapes') local b = require('@project/shapes') "
                         "return a == b and a.area(2, 3) == 6 and loads == nil",
                         error))
        << error.c_str();
    EXPECT_TRUE(lua_toboolean(vm->GetState(), -1)) << "Modules load once, in globals of their own";
    lua_pop(vm->GetState(), 1);

    EXPECT_FALSE(Evaluate(*vm, "require('@missing/shapes')", error));
    EXPECT_NE(error.find("unknown module alias '@missing'"), error.end()) << error.c_str();
}
