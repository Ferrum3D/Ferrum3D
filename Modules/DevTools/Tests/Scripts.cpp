#include <DevTools/BuiltinCommands.h>
#include <DevTools/Console.h>
#include <DevTools/ScriptHost.h>
#include <GameFramework/Components/TransformComponents.h>
#include <gtest/gtest.h>

using namespace FE;
using namespace FE::Commands;
using GameFramework::TransformComponent;

namespace
{
    const Uuid kLamp("6c1d2e3f-4a5b-4c6d-8e7f-1a2b3c4d5e01");


    struct ScriptFixture : testing::Test
    {
        Framework::EntityWorld m_world;
        Framework::EntityRegistry& m_registry = m_world.CreateRegistry(Uuid::Random());
        CommandHost m_host;
        ScriptHost m_scripts{ m_host };
        ConsoleSink m_sink;

        void SetUp() override
        {
            m_host.Attach(m_world);
        }

        void TearDown() override
        {
            m_scripts.StopAll();
            m_host.Detach();
        }

        //! Run a script to its end or first wait; substitutes $lamp and $registry.
        Scripting::ScriptID Run(const festd::string_view source, const ScriptState expected = ScriptState::kFinished)
        {
            festd::string text{ source };
            Replace(text, "$lamp", Fmt::Format("\"{}\"", kLamp));
            Replace(text, "$registry", Fmt::Format("\"{}\"", m_registry.GetKey()));

            festd::string error;
            const Scripting::ScriptID script = m_scripts.Run("test", text, error);
            EXPECT_TRUE(script.IsValid()) << error.c_str();
            EXPECT_EQ(m_scripts.GetState(script), expected) << m_scripts.GetError(script).data();
            return script;
        }

        static void Replace(festd::string& text, const festd::string_view pattern, const festd::string_view value)
        {
            festd::string result;
            uint32_t index = 0;
            while (index < text.size())
            {
                const bool matches =
                    index + pattern.size() <= text.size() && memcmp(text.data() + index, pattern.data(), pattern.size()) == 0;
                if (!matches)
                {
                    result += text.byte_at(index++);
                    continue;
                }

                result.append(value.data(), value.size());
                index += pattern.size();
            }

            text = result;
        }

        void CreateLamp()
        {
            Run("entity.create({ name = 'Lamp', uuid = $lamp, registry = $registry }) component.add($lamp, 'Transform')");
        }

        [[nodiscard]] uint32_t CountTransactions() const
        {
            uint32_t count = 0;
            m_host.GetHistory().VisitTransactions([&count](const TransactionInfo& info) {
                count += !info.m_isUndone;
                return true;
            });

            return count;
        }

        [[nodiscard]] Transform GetLocal() const
        {
            const auto* component = m_world.Find(kLamp, false)->FindComponent<const TransformComponent>();
            return component ? component->m_local : Transform::Identity();
        }

        [[nodiscard]] festd::string GetLastOutput() const
        {
            festd::vector<ConsoleEntry> entries;
            m_sink.CopySince(0, entries);
            for (uint32_t index = entries.size(); index > 0; --index)
            {
                if (entries[index - 1].m_origin == ConsoleOrigin::kOutput)
                    return entries[index - 1].m_text;
            }

            return {};
        }
    };
} // namespace


TEST_F(ScriptFixture, ScriptResumeUndoesAsOneStep)
{
    CreateLamp();
    EXPECT_EQ(CountTransactions(), 1u) << "Creating and adding a component in one resume is one step";
    ASSERT_NE(m_world.Find(kLamp, false), nullptr);

    ASSERT_TRUE(m_host.Undo().IsSuccess());
    EXPECT_EQ(m_world.Find(kLamp, false), nullptr);
}


TEST_F(ScriptFixture, WaitSplitsSteps)
{
    CreateLamp();
    const Scripting::ScriptID script =
        Run("entity.rename($lamp, 'First') wait() entity.rename($lamp, 'Second')", ScriptState::kRunning);
    EXPECT_EQ(CountTransactions(), 2u);

    m_scripts.Tick();
    EXPECT_EQ(m_scripts.GetState(script), ScriptState::kFinished);
    EXPECT_EQ(CountTransactions(), 3u);

    ASSERT_TRUE(m_host.Undo().IsSuccess());
    EXPECT_EQ(m_world.Find(kLamp, false)->GetName(), Env::Name("First"));
}


TEST_F(ScriptFixture, TransactionsLabelTheirStep)
{
    Run("transaction('Make lamp', function() "
        "entity.create({ name = 'Lamp', uuid = $lamp, registry = $registry }) component.add($lamp, 'Transform') end)");

    Env::Name label;
    m_host.GetHistory().VisitTransactions([&label](const TransactionInfo& info) {
        label = info.m_label;
        return true;
    });

    EXPECT_EQ(label, Env::Name("Make lamp"));
    EXPECT_EQ(CountTransactions(), 1u);

    const Scripting::ScriptID failed = Run("transaction('Waiting', function() wait() end)", ScriptState::kFailed);
    EXPECT_NE(m_scripts.GetError(failed).find("inside a transaction"), m_scripts.GetError(failed).end());
}


TEST_F(ScriptFixture, ComponentTablesChangeOnlyTheFieldsTheyName)
{
    CreateLamp();
    Run("component.set($lamp, 'Transform', 'local', { translation = vec(1, 2, 3) })");
    Run("component.set($lamp, 'Transform', 'local', { scale = 2 })");
    Run("world.entity($lamp):set('Transform', 'local.rotation', euler(0, 90, 0))");

    const Transform local = GetLocal();
    EXPECT_EQ(local.Translation(), Vector3(1, 2, 3));
    EXPECT_EQ(local.Scale(), 2.0f);
    EXPECT_NEAR(Math::ToEulerYXZ(local.Rotation()).y, Constants::kPI / 2, 1e-4f);
}


TEST_F(ScriptFixture, ReportsArgumentErrorsWithTheirPath)
{
    CreateLamp();
    const Scripting::ScriptID script =
        Run("component.set($lamp, 'Transform', 'local', { translation = 'up' })", ScriptState::kFailed);
    const festd::string_view error = m_scripts.GetError(script);
    EXPECT_NE(error.find("component.set: value: translation: expected vector or table, got string"), error.end()) << error.data();
    EXPECT_EQ(CountTransactions(), 1u) << "A failed command records nothing";

    const Scripting::ScriptID unknown = Run("component.add($lamp, 'NoSuchComponent')", ScriptState::kFailed);
    EXPECT_NE(m_scripts.GetError(unknown).find("unknown component 'NoSuchComponent'"), m_scripts.GetError(unknown).end());

    const Scripting::ScriptID missing = Run("entity.rename('Ghost', 'Spirit')", ScriptState::kFailed);
    EXPECT_NE(m_scripts.GetError(missing).find("entity: no entity is named 'Ghost'"), m_scripts.GetError(missing).end());

    Run("entity.rename('Lamp', 'Light')");
    EXPECT_EQ(m_world.Find(kLamp, false)->GetName(), Env::Name("Light")) << "Entity arguments accept names";
}


TEST_F(ScriptFixture, EntitiesExposeTheirState)
{
    CreateLamp();
    Run("selection.set({ $lamp })");
    Run("local lamp = sel() "
        "assert(lamp.name == 'Lamp' and lamp.uuid == $lamp and lamp.exists) "
        "assert(lamp.Transform.scale == nil and lamp.Transform['local'].scale == 1) "
        "assert(lamp:has('Transform') and lamp == world.entity('Lamp')) "
        "assert(#world.find({ with = { 'Transform' } }) == 1 and #world.find({ name = 'Other' }) == 0)");

    Run("sel():destroy()");
    Run("assert(not world.entity($lamp))");
}


TEST_F(ScriptFixture, ConsoleInputPrintsValuesAndSharesGlobals)
{
    m_scripts.Evaluate("answer = 41");
    m_scripts.Evaluate("answer + 1");
    EXPECT_EQ(GetLastOutput(), "42");

    m_scripts.Evaluate("{ b = vec(1, 2, 3), a = 'text' }");
    EXPECT_EQ(GetLastOutput(), "{ a = \"text\", b = vector(1, 2, 3) }");

    m_scripts.Evaluate("error('broken')");
    EXPECT_NE(GetLastOutput().find("broken"), GetLastOutput().end());
}


TEST_F(ScriptFixture, CompletesNamesAndDescribesCalls)
{
    festd::vector<festd::string> candidates;
    m_scripts.Complete("print(entity.cr", candidates);
    ASSERT_EQ(candidates.size(), 1u);
    EXPECT_EQ(candidates[0], "entity.create");

    m_scripts.Evaluate("myValue = 1");
    m_scripts.Complete("myV", candidates);
    ASSERT_EQ(candidates.size(), 1u);
    EXPECT_EQ(candidates[0], "myValue");

    festd::string description;
    ASSERT_TRUE(m_scripts.DescribeCall("entity.rename(sel(), ", description));
    EXPECT_TRUE(description.starts_with("entity.rename(entity: Handle?, name: string?)")) << description.c_str();
}


TEST_F(ScriptFixture, RuntimeHostsOnlyExposeRuntimeCommands)
{
    ScriptHostDesc desc;
    desc.m_runtimeCommandsOnly = true;
    ScriptHost runtime{ m_host, desc };

    festd::string error;
    const Scripting::ScriptID script =
        runtime.Run("runtime",
                    "assert(entity == nil and component == nil and undo ~= nil and selection.set ~= nil)\n"
                    "assert(rendering.set ~= nil and rendering.stats ~= nil and camera.place ~= nil)",
                    error);
    EXPECT_EQ(runtime.GetState(script), ScriptState::kFinished) << runtime.GetError(script).data() << error.c_str();
}


TEST(ScriptDeclarations, DeclareEveryCommand)
{
    CommandHost host;
    festd::string declarations;
    ScriptHost::WriteDeclarations(host.GetRegistry(), declarations);

    EXPECT_NE(declarations.find("declare class Entity"), declarations.end());
    EXPECT_NE(declarations.find("declare entity: {"), declarations.end());
    EXPECT_NE(declarations.find("    create: (name: string?, parent: Handle?"), declarations.end()) << declarations.c_str();
    EXPECT_NE(declarations.find("    find: (filter:"), declarations.end());
}
