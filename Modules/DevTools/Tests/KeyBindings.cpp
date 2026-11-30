#include <DevTools/BuiltinCommands.h>
#include <DevTools/KeyBindings.h>
#include <GameFramework/Components/TransformComponents.h>
#include <gtest/gtest.h>

using namespace FE;
using namespace FE::Commands;
using Input::Core::Key;

namespace
{
    struct KeyBindingFixture : testing::Test
    {
        Framework::EntityWorld m_world;
        Framework::EntityRegistry& m_registry = m_world.CreateRegistry(Uuid::Random());
        CommandHost m_host;
        ScriptHost m_scripts{ m_host };
        KeyBindings m_bindings{ m_scripts };
        festd::string m_log;

        void SetUp() override
        {
            ASSERT_TRUE(m_world.Components().Register<GameFramework::TransformComponent>());
            m_host.Attach(m_world);
            for (const char* name : { "a", "b", "c" })
            {
                m_bindings.AddAction(name, [this, name] {
                    m_log += name;
                });
            }
        }

        void TearDown() override
        {
            m_scripts.StopAll();
            m_host.Detach();
        }

        void Press(const Key key, const festd::span<const Key> modifiers = {})
        {
            festd::vector<KeyEvent> events;
            for (const Key modifier : modifiers)
                events.push_back({ modifier, true });

            events.push_back({ key, true });
            events.push_back({ key, false });
            for (const Key modifier : modifiers)
                events.push_back({ modifier, false });

            m_bindings.Dispatch(events);
        }

        festd::string TakeLog()
        {
            festd::string log = m_log;
            m_log.clear();
            return log;
        }

        [[nodiscard]] Env::Name GetLastLabel() const
        {
            Env::Name label;
            m_host.GetHistory().VisitTransactions([&label](const TransactionInfo& info) {
                label = info.m_label;
                return true;
            });

            return label;
        }
    };


    festd::string Format(const festd::string_view text)
    {
        KeyChord chord;
        festd::string result;
        if (KeyChord::Parse(text, chord))
            chord.Format(result);

        return result;
    }
} // namespace


TEST(KeyChords, ParseAndFormat)
{
    EXPECT_EQ(Format("Ctrl+Shift+Z"), "Ctrl+Shift+Z");
    EXPECT_EQ(Format("shift + ctrl + z"), "Ctrl+Shift+Z");
    EXPECT_EQ(Format("`"), "`");
    EXPECT_EQ(Format("F5"), "F5");
    EXPECT_EQ(Format("Del"), "Delete");
    EXPECT_EQ(Format("Ctrl++"), "Ctrl+=");
    EXPECT_EQ(Format("Alt+1"), "Alt+1");
    EXPECT_EQ(Format("Ctrl+Nope"), "");
    EXPECT_EQ(Format("Hyper+A"), "");
    EXPECT_EQ(Format(""), "");
}


TEST_F(KeyBindingFixture, LayersMatchByPriorityWhileTheirContextIsActive)
{
    m_bindings.Bind(Env::Name("global"), "X", "a");
    m_bindings.Bind(Env::Name("viewport"), "X", "b");
    m_bindings.SetLayer(Env::Name("viewport"), 10);

    Press(Key::kX);
    EXPECT_EQ(TakeLog(), "a") << "Inactive layers do not match";

    m_bindings.GetContext().AddTag(Env::Name("viewport"));
    Press(Key::kX);
    EXPECT_EQ(TakeLog(), "b");

    m_bindings.SetLayer(Env::Name("popup"), 100, true);
    m_bindings.GetContext().AddTag(Env::Name("popup"));
    Press(Key::kX);
    EXPECT_EQ(TakeLog(), "") << "A modal layer blocks the layers below it";
}


TEST_F(KeyBindingFixture, ModifiersMustMatchAndHeldKeysDoNotRepeat)
{
    m_bindings.Bind(Env::Name("global"), "Ctrl+Z", "a");
    m_bindings.Bind(Env::Name("global"), "Ctrl+Shift+Z", "b");

    Press(Key::kZ);
    const Key ctrl[] = { Key::kLeftCtrl };
    Press(Key::kZ, ctrl);
    const Key ctrlShift[] = { Key::kLeftCtrl, Key::kLeftShift };
    Press(Key::kZ, ctrlShift);
    EXPECT_EQ(TakeLog(), "ab");

    const KeyEvent held[] = { { Key::kLeftCtrl, true }, { Key::kZ, true }, { Key::kZ, true }, { Key::kZ, true } };
    m_bindings.Dispatch(held);
    EXPECT_EQ(TakeLog(), "a");

    m_bindings.ReleaseKeys();
    const KeyEvent again[] = { { Key::kZ, true } };
    m_bindings.Dispatch(again);
    EXPECT_EQ(TakeLog(), "") << "Without Ctrl after the keys were released";
}


TEST_F(KeyBindingFixture, ConditionsReadContextFacts)
{
    m_bindings.Bind(Env::Name("global"), "Delete", "a");
    m_bindings.Bind(Env::Name("viewport"), "Delete", "b", "selection.any and viewport.focused");
    m_bindings.SetLayer(Env::Name("viewport"), 10);

    KeyContext& context = m_bindings.GetContext();
    context.AddTag(Env::Name("viewport"));
    context.SetFact("selection.any", false);
    context.SetFact("viewport.focused", true);
    Press(Key::kDelete);
    EXPECT_EQ(TakeLog(), "a") << "A binding whose condition fails lets lower bindings match";

    context.SetFact("selection.any", true);
    Press(Key::kDelete);
    EXPECT_EQ(TakeLog(), "b");

    m_bindings.Bind(Env::Name("global"), "D", "c", "selection.count > 2");
    context.SetFact("selection.count", 3.0);
    Press(Key::kD);
    EXPECT_EQ(TakeLog(), "c");
}


TEST_F(KeyBindingFixture, TextInputOnlyRunsTextInputLayers)
{
    m_bindings.Bind(Env::Name("global"), "Ctrl+S", "a");
    m_bindings.Bind(Env::Name("textInput"), "Escape", "b");

    KeyContext& context = m_bindings.GetContext();
    context.m_isTextInput = true;
    const Key ctrl[] = { Key::kLeftCtrl };
    Press(Key::kS, ctrl);
    Press(Key::kEscape);
    EXPECT_EQ(TakeLog(), "b");
}


TEST_F(KeyBindingFixture, BindingsRecordUndoStepsWithTheirLabel)
{
    m_bindings.Bind(Env::Name("global"),
                    "N",
                    Fmt::Format("entity.create({{ name = 'Lamp', registry = '{}' }})", m_registry.GetKey()),
                    {},
                    "Make lamp");
    Press(Key::kN);
    EXPECT_EQ(GetLastLabel(), Env::Name("Make lamp"));

    m_bindings.Bind(Env::Name("global"), "Ctrl+Z", "history.undo");
    const Key ctrl[] = { Key::kLeftCtrl };
    Press(Key::kZ, ctrl);
    EXPECT_FALSE(m_host.GetHistory().CanUndo()) << "Command names run the command";
}


TEST_F(KeyBindingFixture, BindingFilesReplaceRemoveAndAddBindings)
{
    m_bindings.Bind(Env::Name("global"), "X", "a");
    m_bindings.Bind(Env::Name("global"), "Y", "a");

    festd::string error;
    ASSERT_TRUE(m_bindings.LoadOverrides("bindings",
                                         R"(
        return {
            { context = "global", bindings = {
                { keys = "X", run = "b" },
                { keys = "Y", run = false },
                { keys = "Ctrl+K", run = function() entity.create({ name = "From function" }) end, label = "Function" },
            }},
            { context = "viewport", priority = 5, bindings = { { keys = "V", run = "c", when = "true" } } },
        })",
                                         error))
        << error.c_str();

    Press(Key::kX);
    Press(Key::kY);
    EXPECT_EQ(TakeLog(), "b");

    m_bindings.GetContext().AddTag(Env::Name("viewport"));
    Press(Key::kV);
    EXPECT_EQ(TakeLog(), "c");

    festd::string shortcut;
    ASSERT_TRUE(m_bindings.FindShortcut("b", shortcut));
    EXPECT_EQ(shortcut, "X");
    EXPECT_FALSE(m_bindings.FindShortcut("missing", shortcut));

    EXPECT_FALSE(m_bindings.LoadOverrides("broken",
                                          "return { { context = 'global', bindings = { { keys = 'Hyper+Q', run = 'a' } } } }",
                                          error));
    EXPECT_NE(error.find("layer 1: binding 1"), error.end()) << error.c_str();
}
