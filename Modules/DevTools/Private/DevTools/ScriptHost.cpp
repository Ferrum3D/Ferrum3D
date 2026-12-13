#include <Core/Logging/Logger.h>
#include <Core/Strings/Encoding.h>
#include <Core/Threading/Thread.h>
#include <DevTools/BuiltinCommands.h>
#include <DevTools/Console.h>
#include <DevTools/RenderingCommands.h>
#include <DevTools/ScriptHost.h>
#include <DevTools/ValuePathText.h>
#include <GameFramework/Components/TransformComponents.h>
#include <Scripting/Marshal.h>
#include <lua.h>
#include <lualib.h>

// Luau errors unwind native frames without running destructors. Native functions called by scripts therefore do their work
// in helpers that return a message, and raise the error only after every local with a destructor is gone.

namespace FE::Commands
{
    namespace
    {
        using Scripting::ToStringView;

        constexpr int32_t kEntityTag = festd::to_underlying(Scripting::UserdataTag::kEntity);
        constexpr uint32_t kMaxRecords = 64;
        constexpr uint32_t kMaxNameSize = 128;
        constexpr uint32_t kMessageSize = 1024;
        constexpr festd::ascii_view kConsoleLabel = "console";

        // Helpers written in Luau; they run once while the VM is created, before its globals become read-only.
        constexpr festd::ascii_view kPrelude = R"luau(
local Entity = __Entity

function Entity:get(name, path)
    return __getComponent(self, name, path or "")
end

function Entity:has(name)
    return __getComponent(self, name, "") ~= nil
end

if component then
    function Entity:set(name, path, value)
        if value == nil then
            value = path
            path = ""
        end
        return component.set(self, name, path, value)
    end

    function Entity:add(name, value)
        return component.add(self, name, value)
    end

    function Entity:remove(name)
        return component.remove(self, name)
    end
end

if entity then
    function Entity:destroy()
        return entity.destroy(self)
    end

    function Entity:rename(name)
        return entity.rename(self, name)
    end

    function Entity:setParent(parent)
        return entity.set_parent(self, parent)
    end

    function Entity:setActive(active)
        return entity.set_active(self, active)
    end
end

if selection and selection.set then
    function Entity:select()
        return selection.set({ self })
    end
end

undo = if history then history.undo else nil
redo = if history then history.redo else nil

function __queryWorld(filter, components)
    local result = {}
    for _, e in world.find(filter) do
        local values = {}
        for _, name in e.components do
            if components == nil or table.find(components, name) then
                values[name] = e[name]
            end
        end

        table.insert(result, {
            uuid = e.uuid,
            name = e.name,
            active = e.active,
            parent = if e.parent then e.parent.uuid else nil,
            components = values,
        })
    end
    return result
end

function run(path, ...)
    return __load(path)(...)
end

function transaction(label, body)
    __beginTransaction(label)
    local ok, message = pcall(body)
    __endTransaction()
    if not ok then
        error(message, 0)
    end
end

local function formatValue(value, depth, seen)
    local kind = typeof(value)
    if kind == "string" then
        return string.format("%q", value)
    elseif kind == "vector" then
        return string.format("vector(%g, %g, %g)", value.x, value.y, value.z)
    elseif kind ~= "table" then
        return tostring(value)
    elseif seen[value] or depth >= 4 then
        return "{...}"
    end

    seen[value] = true
    local parts = {}
    if #value > 0 then
        for index, item in ipairs(value) do
            if index > 32 then
                table.insert(parts, "...")
                break
            end
            table.insert(parts, formatValue(item, depth + 1, seen))
        end
    else
        local keys = {}
        for key in pairs(value) do
            table.insert(keys, key)
        end
        table.sort(keys, function(a, b)
            return tostring(a) < tostring(b)
        end)
        for index, key in ipairs(keys) do
            if index > 32 then
                table.insert(parts, "...")
                break
            end
            local name = if typeof(key) == "string" and string.match(key, "^[%a_][%w_]*$")
                then key
                else "[" .. formatValue(key, depth + 1, seen) .. "]"
            table.insert(parts, name .. " = " .. formatValue(value[key], depth + 1, seen))
        end
    end
    seen[value] = nil

    if #parts == 0 then
        return "{}"
    end
    return "{ " .. table.concat(parts, ", ") .. " }"
end

function __format(...)
    local parts = {}
    for index = 1, select("#", ...) do
        parts[index] = formatValue(select(index, ...), 0, {})
    end
    return table.concat(parts, "\t")
end
)luau";


        struct HelperDeclaration final
        {
            festd::ascii_view m_namespace;
            festd::ascii_view m_declaration;
        };


        constexpr HelperDeclaration kHelperDeclarations[] = {
            { "world", "entity: (id: string) -> Entity?" },
            { "world", "find: (filter: { with: { string }?, name: string?, active: boolean? }?) -> { Entity }" },
            { "selection", "get: () -> { Entity }" },
        };


        constexpr festd::ascii_view kDeclarationHeader =
            R"luau(-- Luau declarations of the Ferrum development scripting API, written by `ferrum script api`.
-- Load them in luau-lsp with the "luau-lsp.types.definitionFiles" setting.

type Handle = string | Entity

declare class Quat
    x: number
    y: number
    z: number
    w: number
    function euler(self): vector
    function inverse(self): Quat
    function normalized(self): Quat
    function rotate(self, value: vector): vector
end

declare class Entity
    uuid: string
    name: string?
    active: boolean
    exists: boolean
    parent: Entity?
    children: { Entity }
    components: { string }
    function get(self, component: string, path: string?): any
    function has(self, component: string): boolean
    function set(self, component: string, path: any, value: any?): ()
    function add(self, component: string, value: any?): ()
    function remove(self, component: string): ()
    function destroy(self): ()
    function rename(self, name: string): ()
    function setParent(self, parent: Handle?): ()
    function setActive(self, active: boolean): ()
    function select(self): ()
end

declare function vec(x: number?, y: number?, z: number?): vector
declare function quat(x: (number | vector)?, y: number?, z: number?, w: number?): Quat
declare function euler(x: number | vector, y: number?, z: number?): Quat
declare function wait(frames: number?): ()
declare function sel(): Entity?
declare function undo(): ()
declare function redo(): ()
declare function run(path: string, ...: any): ...any
declare function transaction(label: string, body: () -> ()): ()
)luau";


        void CopyMessage(const festd::span<char> buffer, const festd::string_view message)
        {
            const uint32_t size = Math::Min(message.size(), static_cast<uint32_t>(buffer.size()) - 1);
            memcpy(buffer.data(), message.data(), size);
            buffer[size] = 0;
        }


        [[nodiscard]] bool IsArgumentField(const Rtti::FieldInfo& field)
        {
            constexpr auto kExcluded = Rtti::FieldFlags::kStatic | Rtti::FieldFlags::kTransient | Rtti::FieldFlags::kPointer;
            return festd::to_underlying(field.m_flags & kExcluded) == 0;
        }


        [[nodiscard]] festd::ascii_view ToView(const Env::Name name)
        {
            return name.IsValid() ? festd::ascii_view{ name } : festd::ascii_view{};
        }


        void PushView(lua_State* state, const festd::ascii_view text)
        {
            lua_pushlstring(state, text.data(), text.size());
        }


        void PushEntity(lua_State* state, const Uuid uuid)
        {
            void* data = lua_newuserdatataggedwithmetatable(state, sizeof(Uuid), kEntityTag);
            memcpy(data, &uuid, sizeof(Uuid));
        }


        bool ToEntity(lua_State* state, const int32_t index, Uuid& result)
        {
            const void* data = lua_touserdatatagged(state, index, kEntityTag);
            if (data == nullptr)
                return false;

            memcpy(&result, data, sizeof(Uuid));
            return true;
        }


        ScriptHost& GetHost(lua_State* state)
        {
            return *static_cast<ScriptHost*>(lua_tolightuserdata(state, lua_upvalueindex(1)));
        }


        Framework::EntityWorld* GetWorld(ScriptHost& host)
        {
            return host.GetCommands().GetWorld().GetWorld();
        }


        template<class TCallback>
        bool VisitSubtree(Framework::Entity& entity, TCallback& callback)
        {
            if (!callback(entity))
                return false;

            for (Framework::Entity* child = entity.GetFirstChild(); child; child = child->GetNextSibling())
            {
                if (!VisitSubtree(*child, callback))
                    return false;
            }

            return true;
        }


        //! @brief Visit every entity of a world, parents before children; the callback returns false to stop.
        template<class TCallback>
        void VisitEntities(const Framework::EntityWorld& world, TCallback&& callback)
        {
            world.TraverseRoots([&callback](Framework::Entity& root) {
                return VisitSubtree(root, callback);
            });
        }


        //! @brief Push a component value of an entity, or a value nested in it; pushes nothing when the entity lacks it.
        bool PushComponentValue(ScriptHost& host, lua_State* state, const Uuid entity, const Rtti::Type& type,
                                const festd::string_view path, festd::string& error)
        {
            const WorldDocument& world = host.GetCommands().GetWorld();
            const Framework::Entity* found = world.Find(entity);
            const void* authored = found ? world.GetAuthoredComponent(*found, type.m_id) : nullptr;
            if (authored == nullptr)
                return false;

            Rtti::Any copy;
            if (!CopyAuthored(type, authored, copy))
            {
                error = Fmt::Format("{} cannot be copied", type.m_name);
                return false;
            }

            Rtti::ValuePath steps;
            const Rtti::ValueRef value = ParseValuePath(type, copy.GetValue(), path, steps, error);
            if (!value)
                return false;

            Scripting::Push(state, *value.m_type, value.m_value);
            return true;
        }


        //! @brief Push a property of an entity; pushes nothing for unknown names and entities that no longer exist.
        bool PushEntityProperty(ScriptHost& host, lua_State* state, const Uuid uuid, const festd::string_view key)
        {
            const WorldDocument& world = host.GetCommands().GetWorld();
            Framework::Entity* entity = world.Find(uuid);
            if (key == "uuid")
            {
                const festd::fixed_string text = Fmt::FixedFormat("{}", uuid);
                lua_pushlstring(state, text.data(), text.size());
                return true;
            }

            if (key == "exists")
            {
                lua_pushboolean(state, entity != nullptr);
                return true;
            }

            if (entity == nullptr)
                return false;

            if (key == "name")
            {
                PushView(state, ToView(entity->GetName()));
                return true;
            }

            if (key == "active")
            {
                lua_pushboolean(state, entity->IsActive());
                return true;
            }

            if (key == "parent")
            {
                if (entity->GetParent() == nullptr)
                    return false;

                PushEntity(state, entity->GetParent()->GetUuid());
                return true;
            }

            if (key == "children")
            {
                lua_newtable(state);
                int32_t index = 1;
                for (Framework::Entity* child = entity->GetFirstChild(); child; child = child->GetNextSibling())
                {
                    PushEntity(state, child->GetUuid());
                    lua_rawseti(state, -2, index++);
                }

                return true;
            }

            if (key == "components")
            {
                lua_newtable(state);
                int32_t index = 1;
                for (const Framework::EntityComponentInfo* component : world.GetWorld()->GetComponents(*entity))
                {
                    if (component->m_policy.m_transient)
                        continue;

                    PushView(state, Scripting::GetShortTypeName(*component->m_type));
                    lua_rawseti(state, -2, index++);
                }

                return true;
            }

            festd::string error;
            const Rtti::Type* type = host.FindComponentType(key, error);
            return type && PushComponentValue(host, state, uuid, *type, "", error);
        }


        int32_t EntityIndex(lua_State* state)
        {
            Uuid uuid;
            if (!ToEntity(state, 1, uuid))
                luaL_typeerror(state, 1, "Entity");

            lua_pushvalue(state, 2);
            lua_rawget(state, lua_upvalueindex(2));
            if (!lua_isnil(state, -1))
                return 1;

            lua_pop(state, 1);
            festd::string_view key;
            if (!ToStringView(state, 2, key) || !PushEntityProperty(GetHost(state), state, uuid, key))
                lua_pushnil(state);

            return 1;
        }


        int32_t EntityNewIndex(lua_State* state)
        {
            luaL_error(state, "entity properties are read-only; change them with commands, e.g. e:set(\"Transform\", ...)");
        }


        int32_t EntityEqual(lua_State* state)
        {
            Uuid lhs;
            Uuid rhs;
            lua_pushboolean(state, ToEntity(state, 1, lhs) && ToEntity(state, 2, rhs) && lhs == rhs);
            return 1;
        }


        int32_t EntityToString(lua_State* state)
        {
            Uuid uuid;
            if (!ToEntity(state, 1, uuid))
                luaL_typeerror(state, 1, "Entity");

            const Framework::Entity* entity = GetHost(state).GetCommands().GetWorld().Find(uuid);
            const festd::ascii_view name = entity ? ToView(entity->GetName()) : festd::ascii_view{ "destroyed" };
            const festd::fixed_string text = Fmt::FixedFormat("Entity({}, {})", name, uuid);
            lua_pushlstring(state, text.data(), text.size());
            return 1;
        }


        //! @brief The entity an argument names: an entity, its UUID string, or with byName also its name.
        bool ReadEntity(ScriptHost& host, lua_State* state, const int32_t index, const bool byName, Uuid& result,
                        festd::string& error)
        {
            if (ToEntity(state, index, result))
                return true;

            festd::string_view text;
            if (!ToStringView(state, index, text))
            {
                error = Fmt::Format("expected an entity or a UUID string, got {}", luaL_typename(state, index));
                return false;
            }

            if (Scripting::ParseUuid(text, result))
                return true;

            const Framework::EntityWorld* world = GetWorld(host);
            if (!byName || world == nullptr)
            {
                error = Fmt::Format("'{}' is not a UUID", text);
                return false;
            }

            result = Uuid::kNull;
            VisitEntities(*world, [&result, text](const Framework::Entity& entity) {
                if (festd::string_view{ ToView(entity.GetName()) } != text)
                    return true;

                result = entity.GetUuid();
                return false;
            });

            return true;
        }


        int32_t GetComponentImpl(lua_State* state, const festd::span<char> message)
        {
            ScriptHost& host = GetHost(state);
            festd::string error;
            Uuid entity;
            festd::string_view name;
            festd::string_view path;
            if (!ReadEntity(host, state, 1, false, entity, error))
            {
                CopyMessage(message, error);
                return -1;
            }

            if (!ToStringView(state, 2, name))
            {
                CopyMessage(message, "expected a component name");
                return -1;
            }

            if (!lua_isnoneornil(state, 3) && !ToStringView(state, 3, path))
            {
                CopyMessage(message, "expected a value path, e.g. \"local.translation\"");
                return -1;
            }

            const Rtti::Type* type = host.FindComponentType(name, error);
            if (type == nullptr)
            {
                CopyMessage(message, error);
                return -1;
            }

            if (PushComponentValue(host, state, entity, *type, path, error))
                return 1;

            if (!error.empty())
            {
                CopyMessage(message, error);
                return -1;
            }

            lua_pushnil(state);
            return 1;
        }


        int32_t GetComponent(lua_State* state)
        {
            char message[kMessageSize];
            const int32_t results = GetComponentImpl(state, message);
            if (results < 0)
                luaL_error(state, "%s", message);

            return results;
        }


        int32_t GetPrimarySelection(lua_State* state)
        {
            const Uuid primary = GetHost(state).GetCommands().GetSelection().GetPrimary();
            if (primary == Uuid::kNull)
                lua_pushnil(state);
            else
                PushEntity(state, primary);

            return 1;
        }


        int32_t GetSelection(lua_State* state)
        {
            const festd::span<const Uuid> selection = GetHost(state).GetCommands().GetSelection().GetSelection();
            lua_createtable(state, static_cast<int32_t>(selection.size()), 0);
            for (uint32_t index = 0; index < selection.size(); ++index)
            {
                PushEntity(state, selection[index]);
                lua_rawseti(state, -2, static_cast<int32_t>(index + 1));
            }

            return 1;
        }


        int32_t FindEntityImpl(lua_State* state, const festd::span<char> message)
        {
            ScriptHost& host = GetHost(state);
            festd::string error;
            Uuid entity;
            if (!ReadEntity(host, state, 1, true, entity, error))
            {
                CopyMessage(message, error);
                return -1;
            }

            if (host.GetCommands().GetWorld().Find(entity) == nullptr)
                lua_pushnil(state);
            else
                PushEntity(state, entity);

            return 1;
        }


        int32_t FindEntity(lua_State* state)
        {
            char message[kMessageSize];
            const int32_t results = FindEntityImpl(state, message);
            if (results < 0)
                luaL_error(state, "%s", message);

            return results;
        }


        struct EntityFilter final
        {
            festd::inline_vector<Rtti::TypeID, 8> m_components;
            festd::string m_name;
            bool m_hasName = false;
            bool m_hasActive = false;
            bool m_active = false;
        };


        bool ReadEntityFilter(ScriptHost& host, lua_State* state, EntityFilter& filter, festd::string& error)
        {
            if (lua_isnoneornil(state, 1))
                return true;

            if (!lua_istable(state, 1))
            {
                error = "expected a filter table, e.g. { with = { \"Mesh\" } }";
                return false;
            }

            lua_getfield(state, 1, "with");
            if (lua_istable(state, -1))
            {
                const int32_t count = lua_objlen(state, -1);
                for (int32_t index = 1; index <= count; ++index)
                {
                    lua_rawgeti(state, -1, index);
                    festd::string_view name;
                    const Rtti::Type* type = ToStringView(state, -1, name) ? host.FindComponentType(name, error) : nullptr;
                    lua_pop(state, 1);
                    if (type == nullptr)
                    {
                        lua_pop(state, 1);
                        if (error.empty())
                            error = "'with' lists component names";

                        return false;
                    }

                    filter.m_components.push_back(type->m_id);
                }
            }

            lua_pop(state, 1);
            lua_getfield(state, 1, "name");
            festd::string_view name;
            filter.m_hasName = ToStringView(state, -1, name);
            filter.m_name = name;
            lua_pop(state, 1);

            lua_getfield(state, 1, "active");
            filter.m_hasActive = lua_isboolean(state, -1);
            filter.m_active = lua_toboolean(state, -1) != 0;
            lua_pop(state, 1);
            return true;
        }


        [[nodiscard]] bool Matches(const Framework::EntityWorld& world, const Framework::Entity& entity,
                                   const EntityFilter& filter)
        {
            if (filter.m_hasName && festd::string_view{ ToView(entity.GetName()) } != festd::string_view{ filter.m_name })
                return false;

            if (filter.m_hasActive && entity.IsActive() != filter.m_active)
                return false;

            for (const Rtti::TypeID component : filter.m_components)
            {
                bool hasComponent = false;
                for (const Framework::EntityComponentInfo* info : world.GetComponents(entity))
                    hasComponent |= info->m_type->m_id == component;

                if (!hasComponent)
                    return false;
            }

            return true;
        }


        int32_t FindEntitiesImpl(lua_State* state, const festd::span<char> message)
        {
            ScriptHost& host = GetHost(state);
            EntityFilter filter;
            festd::string error;
            if (!ReadEntityFilter(host, state, filter, error))
            {
                CopyMessage(message, error);
                return -1;
            }

            lua_newtable(state);
            const Framework::EntityWorld* world = GetWorld(host);
            if (world == nullptr)
                return 1;

            int32_t index = 1;
            VisitEntities(*world, [state, world, &filter, &index](const Framework::Entity& entity) {
                if (Matches(*world, entity, filter))
                {
                    PushEntity(state, entity.GetUuid());
                    lua_rawseti(state, -2, index++);
                }

                return true;
            });

            return 1;
        }


        int32_t FindEntities(lua_State* state)
        {
            char message[kMessageSize];
            const int32_t results = FindEntitiesImpl(state, message);
            if (results < 0)
                luaL_error(state, "%s", message);

            return results;
        }


        int32_t LoadImpl(lua_State* state, const festd::span<char> message)
        {
            festd::string_view path;
            if (!ToStringView(state, 1, path))
            {
                CopyMessage(message, "run expects a path, e.g. \"@project/tools/scatter\"");
                return -1;
            }

            festd::string error;
            if (!Scripting::VM::Get(state).LoadFile(state, path, error))
            {
                CopyMessage(message, error);
                return -1;
            }

            return 1;
        }


        int32_t Load(lua_State* state)
        {
            char message[kMessageSize];
            const int32_t results = LoadImpl(state, message);
            if (results < 0)
                luaL_error(state, "%s", message);

            return results;
        }


        int32_t BeginTransaction(lua_State* state)
        {
            char message[kMessageSize];
            if (!GetHost(state).OpenScriptTransaction(state, message))
                luaL_error(state, "%s", message);

            return 0;
        }


        int32_t EndTransaction(lua_State* state)
        {
            GetHost(state).CloseScriptTransaction();
            return 0;
        }


        int32_t InvokeCommandFunction(lua_State* state)
        {
            char message[kMessageSize];
            const auto* info = static_cast<const CommandInfo*>(lua_tolightuserdata(state, lua_upvalueindex(2)));
            const int32_t results = GetHost(state).InvokeCommand(state, *info, message);
            if (results < 0)
                luaL_error(state, "%s", message);

            return results;
        }


        void SetHostFunction(lua_State* state, ScriptHost& host, const char* name, const lua_CFunction function)
        {
            lua_pushlightuserdata(state, &host);
            lua_pushcclosure(state, function, name, 1);
            lua_setfield(state, -2, name);
        }


        //! @brief Push the table at a dotted path in the globals, creating the tables that are missing.
        void PushNamespace(lua_State* state, const festd::ascii_view path)
        {
            lua_pushvalue(state, LUA_GLOBALSINDEX);
            uint32_t start = 0;
            while (start < path.size())
            {
                uint32_t end = start;
                while (end < path.size() && path[end] != '.')
                    ++end;

                char segment[kMaxNameSize];
                const uint32_t size = Math::Min(end - start, kMaxNameSize - 1);
                memcpy(segment, path.data() + start, size);
                segment[size] = 0;

                lua_getfield(state, -1, segment);
                if (!lua_istable(state, -1))
                {
                    lua_pop(state, 1);
                    lua_newtable(state);
                    lua_pushvalue(state, -1);
                    lua_setfield(state, -3, segment);
                }

                lua_remove(state, -2);
                start = end + 1;
            }
        }


        void RegisterCommand(lua_State* state, ScriptHost& host, const CommandInfo& info)
        {
            const festd::ascii_view name = ToView(info.m_name);
            const size_t separator = name.rfind('.');
            const festd::ascii_view space =
                separator == festd::ascii_view::npos ? festd::ascii_view{} : name.substr(0, separator);
            const festd::ascii_view function = separator == festd::ascii_view::npos ? name : name.substr(separator + 1);

            char functionName[kMaxNameSize];
            const uint32_t size = Math::Min(static_cast<uint32_t>(function.size()), kMaxNameSize - 1);
            memcpy(functionName, function.data(), size);
            functionName[size] = 0;

            PushNamespace(state, space);
            lua_pushlightuserdata(state, &host);
            lua_pushlightuserdata(state, const_cast<CommandInfo*>(&info));
            lua_pushcclosure(state, InvokeCommandFunction, info.m_name.c_str(), 2);
            lua_setfield(state, -2, functionName);
            lua_pop(state, 1);
        }


        //! @brief Entity arguments: an entity, its UUID string or its name.
        bool ReadEntityArgument(ScriptHost& host, lua_State* state, const int32_t index, void* field, festd::string& error)
        {
            auto& result = *static_cast<Uuid*>(field);
            if (!ReadEntity(host, state, index, true, result, error))
                return false;

            if (result != Uuid::kNull)
                return true;

            festd::string_view name;
            ToStringView(state, index, name);
            error = Fmt::Format("no entity is named '{}'", name);
            return false;
        }


        [[nodiscard]] bool IsEntityField(const Rtti::FieldInfo& field)
        {
            const festd::ascii_view name = field.m_name;
            return field.m_type->m_shape == Rtti::TypeShape::kHandle && (name == "m_entity" || name == "m_parent");
        }


        bool ReadComponentArgument(ScriptHost& host, lua_State* state, const int32_t index, void* field, festd::string& error)
        {
            auto& result = *static_cast<Uuid*>(field);
            festd::string_view name;
            if (!ToStringView(state, index, name))
                return Scripting::ReadUuid(state, index, result, error);

            if (Scripting::ParseUuid(name, result))
                return true;

            const Rtti::Type* type = host.FindComponentType(name, error);
            if (type == nullptr)
                return false;

            result = type->m_id;
            return true;
        }


        bool ReadServiceArgument(ScriptHost& host, lua_State* state, const int32_t index, void* field, festd::string& error)
        {
            auto& result = *static_cast<Uuid*>(field);
            festd::string_view name;
            if (!ToStringView(state, index, name))
                return Scripting::ReadUuid(state, index, result, error);

            if (Scripting::ParseUuid(name, result))
                return true;

            const Rtti::Type* type = host.FindServiceType(name, error);
            if (type == nullptr)
                return false;

            result = type->m_id;
            return true;
        }


        bool PrepareAddedComponent(ScriptHost&, const void* command, void* field, festd::string& error)
        {
            const auto& add = *static_cast<const AddComponentCommand*>(command);
            const Rtti::Type* type = Rtti::TypeRegistry::FindType(add.m_component);
            if (type == nullptr)
            {
                error = "name the component before its value";
                return false;
            }

            if (!static_cast<Rtti::Any*>(field)->Emplace(*type))
            {
                error = Fmt::Format("{} cannot be constructed", type->m_name);
                return false;
            }

            return true;
        }


        bool PrepareComponentValue(ScriptHost& host, const void* command, void* field, festd::string& error)
        {
            const auto& set = *static_cast<const SetComponentCommand*>(command);
            const Rtti::Type* type = Rtti::TypeRegistry::FindType(set.m_component);
            if (type == nullptr)
            {
                error = "name the component before its value";
                return false;
            }

            // The current value lets a table change only the fields it names.
            const WorldDocument& world = host.GetCommands().GetWorld();
            const Framework::Entity* entity = world.Find(set.m_entity);
            const void* authored = entity ? world.GetAuthoredComponent(*entity, type->m_id) : nullptr;

            Rtti::Any component;
            const bool hasComponent = authored ? CopyAuthored(*type, authored, component) : component.Emplace(*type);
            if (!hasComponent)
            {
                error = Fmt::Format("{} cannot be constructed", type->m_name);
                return false;
            }

            Rtti::ValuePath steps;
            const Rtti::ValueRef target = ParseValuePath(*type, component.GetValue(), set.m_path, steps, error);
            if (!target)
                return false;

            return static_cast<Rtti::Any*>(field)->Copy(*target.m_type, target.m_value);
        }


        bool PrepareServiceSettings(ScriptHost& host, const void* command, void* field, festd::string& error)
        {
            const auto& set = *static_cast<const SetServiceCommand*>(command);
            Framework::WorldService* service = host.GetCommands().GetWorld().FindService(set.m_service);
            if (service == nullptr)
            {
                error = "name a service of the world before its settings";
                return false;
            }

            const Rtti::Type& type = service->RTTI_GetDynamicType();
            if (type.m_captureConfiguration == nullptr)
            {
                error = Fmt::Format("{} applies settings at world start", type.m_name);
                return false;
            }

            *static_cast<Rtti::Any*>(field) = type.m_captureConfiguration(service->RTTI_GetDynamicObject());
            return true;
        }


        bool PrepareRenderingSettings(ScriptHost& host, const void*, void* field, festd::string& error)
        {
            const Framework::EntityWorld* world = host.GetCommands().GetWorld().GetWorld();
            const auto* graphics = world ? world->FindService<GameFramework::WorldGraphicsSceneService>() : nullptr;
            if (graphics == nullptr)
            {
                error = "the world has no graphics scene";
                return false;
            }

            *static_cast<GameFramework::CameraViewSettings*>(field) = graphics->GetCameraViewSettings();
            return true;
        }


        bool PrepareCameraTransform(ScriptHost& host, const void* command, void* field, festd::string& error)
        {
            const auto& place = *static_cast<const PlaceCameraCommand*>(command);
            const WorldDocument& world = host.GetCommands().GetWorld();
            const Framework::Entity* camera = FindCamera(world, place.m_entity);
            if (camera == nullptr)
            {
                error = "no camera to place";
                return false;
            }

            const void* authored = world.GetAuthoredComponent(*camera, Rtti::GetTypeID<GameFramework::TransformComponent>());
            if (authored != nullptr)
                *static_cast<Transform*>(field) = static_cast<const GameFramework::TransformComponent*>(authored)->m_local;

            return true;
        }


        //! @brief Script names of the argument fields of a command, in order.
        void CollectArguments(const Rtti::Type& type, festd::inline_vector<const Rtti::FieldInfo*, 16>& result)
        {
            for (const Rtti::FieldInfo& field : type.m_fields)
            {
                if (IsArgumentField(field))
                    result.push_back(&field);
            }
        }


        [[nodiscard]] bool IsArgumentName(const festd::span<const Rtti::FieldInfo* const> fields, const festd::string_view key)
        {
            for (const Rtti::FieldInfo* field : fields)
            {
                char buffer[kMaxNameSize];
                if (key == festd::string_view{ Scripting::GetFieldName(field->m_name, buffer) })
                    return true;
            }

            return false;
        }


        //! @brief Whether a single table argument names the arguments instead of being the first one.
        [[nodiscard]] bool IsNamedArgumentTable(lua_State* state, const festd::span<const Rtti::FieldInfo* const> fields)
        {
            if (lua_gettop(state) != 1 || !lua_istable(state, 1))
                return false;

            bool hasKeys = false;
            bool isNamed = true;
            lua_pushnil(state);
            while (lua_next(state, 1) != 0)
            {
                hasKeys = true;
                festd::string_view key;
                isNamed &= ToStringView(state, -2, key) && IsArgumentName(fields, key);
                lua_pop(state, 1);
            }

            return hasKeys && isNamed;
        }


        void AppendSignature(const CommandInfo& info, festd::string& result)
        {
            festd::inline_vector<const Rtti::FieldInfo*, 16> fields;
            CollectArguments(*info.m_type, fields);

            const festd::ascii_view name = ToView(info.m_name);
            result.append(name.data(), static_cast<uint32_t>(name.size()));
            result += "(";
            for (uint32_t index = 0; index < fields.size(); ++index)
            {
                if (index > 0)
                    result += ", ";

                char buffer[kMaxNameSize];
                const festd::ascii_view fieldName = Scripting::GetFieldName(fields[index]->m_name, buffer);
                result.append(fieldName.data(), static_cast<uint32_t>(fieldName.size()));
                result += ": ";
                if (fields[index]->m_type->m_id == Rtti::GetTypeID<Rtti::Any>())
                    result += "any";
                else
                    Scripting::AppendTypeAnnotation(*fields[index]->m_type, result, 1);

                result += "?";
            }

            result += ")";
        }


        [[nodiscard]] bool IsNameByte(const char byte)
        {
            return ASCII::IsLetter(byte) || ASCII::IsDigit(byte) || byte == '_';
        }


        void CollectKeys(lua_State* thread, const int32_t table, const festd::string_view prefix,
                         festd::vector<festd::string>& result)
        {
            lua_pushnil(thread);
            while (lua_next(thread, table) != 0)
            {
                festd::string_view key;
                const bool isCandidate = ToStringView(thread, -2, key) && key.starts_with(prefix) && !key.starts_with("__");
                if (isCandidate)
                    result.push_back(festd::string{ key });

                lua_pop(thread, 1);
            }
        }
    } // namespace


    ScriptHost::ScriptHost(CommandHost& commands, const ScriptHostDesc& desc)
        : m_commands(&commands)
        , m_runtimeCommandsOnly(desc.m_runtimeCommandsOnly)
    {
        AddArgumentHandler(Rtti::GetTypeID<AddComponentCommand>(), "m_component", { .m_read = &ReadComponentArgument });
        AddArgumentHandler(Rtti::GetTypeID<AddComponentCommand>(), "m_value", { .m_prepare = &PrepareAddedComponent });
        AddArgumentHandler(Rtti::GetTypeID<RemoveComponentCommand>(), "m_component", { .m_read = &ReadComponentArgument });
        AddArgumentHandler(Rtti::GetTypeID<SetComponentCommand>(), "m_component", { .m_read = &ReadComponentArgument });
        AddArgumentHandler(Rtti::GetTypeID<SetComponentCommand>(), "m_value", { .m_prepare = &PrepareComponentValue });
        AddArgumentHandler(Rtti::GetTypeID<SetServiceCommand>(), "m_service", { .m_read = &ReadServiceArgument });
        AddArgumentHandler(Rtti::GetTypeID<SetServiceCommand>(), "m_configuration", { .m_prepare = &PrepareServiceSettings });
        AddArgumentHandler(Rtti::GetTypeID<SetRenderingSettingsCommand>(),
                           "m_settings",
                           { .m_prepare = &PrepareRenderingSettings });
        AddArgumentHandler(Rtti::GetTypeID<PlaceCameraCommand>(), "m_transform", { .m_prepare = &PrepareCameraTransform });
        for (const CommandInfo& info : commands.GetRegistry().GetCommands())
        {
            for (const Rtti::FieldInfo& field : info.m_type->m_fields)
            {
                if (IsEntityField(field))
                    AddArgumentHandler(info.m_type->m_id, field.m_name, { .m_read = &ReadEntityArgument });
            }
        }

        const Scripting::Library library{ "development", &ScriptHost::RegisterLibrary, this, kPrelude };
        Scripting::VMDesc vmDesc;
        vmDesc.m_kind = Scripting::EnvironmentKind::kDevelopment;
        vmDesc.m_libraries = festd::span{ &library, 1 };
        vmDesc.m_aliases = desc.m_aliases;
        vmDesc.m_timeoutMilliseconds = desc.m_timeoutMilliseconds;
        m_vm = Scripting::VM::Create(vmDesc);
        FE_Assert(m_vm, "The development script library failed to load");

        m_vm->SetListener(this);
        m_console = m_vm->CreateEnvironment();
        m_capture.m_host = this;
    }


    ScriptHost::~ScriptHost()
    {
        m_vm->SetListener(nullptr);
        m_vm->ReleaseAll();
    }


    void ScriptHost::Submit(const festd::string_view input)
    {
        if (!input.strip().empty())
            m_submitted.push_back(festd::string{ input });
    }


    void ScriptHost::Evaluate(const festd::string_view input)
    {
        {
            const ConsoleOriginScope origin{ ConsoleOrigin::kInput };
            Logger::LogInfo("> {}", input);
        }

        // Expressions print their values, so "return <input>" is tried first.
        festd::string error;
        const festd::string expression = Fmt::Format("return {}", input);
        Scripting::ScriptID script = m_vm->Start(kConsoleLabel, expression, error, m_console);
        if (!script.IsValid())
        {
            error.clear();
            script = m_vm->Start(kConsoleLabel, input, error, m_console);
        }

        if (!script.IsValid())
        {
            const ConsoleOriginScope origin{ ConsoleOrigin::kOutput };
            Logger::LogError("{}", error);
            return;
        }

        ScriptRecord& record = m_records.push_back();
        record.m_script = script;
        record.m_source = Source::kConsole;
        record.m_label = Env::Name{ std::string_view{ kConsoleLabel.data(), kConsoleLabel.size() } };
        record.m_printsResults = true;

        if (m_vm->Resume(script, 0, error) != Scripting::RunStatus::kYielded)
            m_vm->Release(script);
    }


    Scripting::ScriptID ScriptHost::Run(const festd::string_view name, const festd::string_view source, festd::string& error,
                                        const Source origin)
    {
        ScriptRunOptions options;
        options.m_name = name;
        options.m_source = origin;
        return Start(source, std::move(options), false, error);
    }


    Scripting::ScriptID ScriptHost::Run(const festd::string_view source, ScriptRunOptions&& options, festd::string& error)
    {
        return Start(source, std::move(options), false, error);
    }


    Scripting::ScriptID ScriptHost::RunFunction(const festd::string_view name, const int32_t functionReference,
                                                const Source origin, festd::string& error)
    {
        const Scripting::ScriptID script = m_vm->StartFunction(name, functionReference, error);
        if (!script.IsValid())
            return {};

        ScriptRunOptions options;
        options.m_name = name;
        options.m_source = origin;
        return Launch(script, std::move(options), false, error);
    }


    Scripting::ScriptID ScriptHost::RunFile(const festd::string_view path, festd::string& error)
    {
        const festd::string name{ IO::GetStem(path) };

        ScriptRunOptions options;
        options.m_name = name;
        options.m_pushArguments = [path](lua_State* thread) {
            lua_pushlstring(thread, path.data(), path.size());
            return 1;
        };

        return Start("return run(...)", std::move(options), false, error);
    }


    Scripting::ScriptID ScriptHost::Start(const festd::string_view source, ScriptRunOptions&& options, const bool printsResults,
                                          festd::string& error)
    {
        const Scripting::ScriptID script = m_vm->Start(options.m_name, source, error);
        if (!script.IsValid())
            return {};

        return Launch(script, std::move(options), printsResults, error);
    }


    Scripting::ScriptID ScriptHost::Launch(const Scripting::ScriptID script, ScriptRunOptions&& options, const bool printsResults,
                                           festd::string& error)
    {
        ScriptRecord& record = m_records.push_back();
        record.m_script = script;
        record.m_source = options.m_source;
        record.m_label = Env::Name{ std::string_view{ options.m_name.data(), options.m_name.size() } };
        record.m_printsResults = printsResults;
        record.m_capturesOutput = options.m_capturesOutput;
        record.m_onCompleted = std::move(options.m_onCompleted);

        lua_State* thread = m_vm->GetThread(script);
        const int32_t argumentCount = options.m_pushArguments ? options.m_pushArguments(thread) : 0;
        const Scripting::RunStatus status = m_vm->Resume(script, argumentCount, error);
        if (status != Scripting::RunStatus::kYielded)
            m_vm->Release(script);

        return script;
    }


    void ScriptHost::Complete(ScriptRecord& record, lua_State* thread)
    {
        record.m_capturesOutput = false;
        if (!record.m_onCompleted)
            return;

        // The completion may start scripts, which can move the records.
        const ScriptCompletion completion = std::move(record.m_onCompleted);
        const festd::string output = std::move(record.m_output);
        const festd::string error = record.m_error;
        const ScriptState state = record.m_state;
        record.m_onCompleted = nullptr;
        record.m_output.clear();
        completion(thread, state, error, output);
    }


    void ScriptHost::OutputCapture::Log(const Logger::Severity, const SourceLocation, const festd::string_view message)
    {
        if (m_host == nullptr || !Threading::IsMainThread())
            return;

        ScriptRecord* record = m_host->FindRecord(m_host->m_running);
        if (record == nullptr || !record->m_capturesOutput)
            return;

        record->m_output.append(message.data(), message.size());
        record->m_output += "\n";
    }


    ScriptState ScriptHost::GetState(const Scripting::ScriptID script) const
    {
        const ScriptRecord* record = FindRecord(script);
        return record ? record->m_state : ScriptState::kUnknown;
    }


    festd::string_view ScriptHost::GetError(const Scripting::ScriptID script) const
    {
        const ScriptRecord* record = FindRecord(script);
        return record ? festd::string_view{ record->m_error } : festd::string_view{};
    }


    void ScriptHost::Tick()
    {
        festd::vector<festd::string> submitted = std::move(m_submitted);
        m_submitted.clear();
        for (const festd::string& input : submitted)
            Evaluate(input);

        m_vm->Tick();
    }


    void ScriptHost::StopAll()
    {
        if (m_running.IsValid())
            CloseScriptTransaction();

        m_vm->ReleaseAll();

        // Completions may start scripts, so the records are visited by script rather than by reference.
        festd::inline_vector<Scripting::ScriptID, 8> stopped;
        for (ScriptRecord& record : m_records)
        {
            if (record.m_state != ScriptState::kRunning)
                continue;

            record.m_state = ScriptState::kFailed;
            record.m_error = "the script was stopped";
            stopped.push_back(record.m_script);
        }

        for (const Scripting::ScriptID script : stopped)
        {
            if (ScriptRecord* record = FindRecord(script))
                Complete(*record, nullptr);
        }
    }


    void ScriptHost::BeforeWorldUpdate(Framework::EntityWorld&)
    {
        Tick();
    }


    void ScriptHost::OnWorldUnloading(Framework::EntityWorld&)
    {
        StopAll();
    }


    void ScriptHost::Complete(const festd::string_view text, festd::vector<festd::string>& candidates)
    {
        candidates.clear();

        uint32_t start = text.size();
        while (start > 0 && (IsNameByte(text.byte_at(start - 1)) || text.byte_at(start - 1) == '.'))
            --start;

        const festd::ascii_view token = text.substr_ascii(start);
        const size_t separator = token.rfind('.');
        const festd::ascii_view base = separator == festd::ascii_view::npos ? festd::ascii_view{} : token.substr(0, separator);
        const festd::ascii_view prefix = separator == festd::ascii_view::npos ? token : token.substr(separator + 1);

        lua_State* thread = m_vm->GetEnvironmentThread(m_console);
        const int32_t top = lua_gettop(thread);
        lua_pushvalue(thread, LUA_GLOBALSINDEX);

        uint32_t segmentStart = 0;
        while (segmentStart < base.size())
        {
            uint32_t segmentEnd = segmentStart;
            while (segmentEnd < base.size() && base[segmentEnd] != '.')
                ++segmentEnd;

            char segment[kMaxNameSize];
            const uint32_t size = Math::Min(segmentEnd - segmentStart, kMaxNameSize - 1);
            memcpy(segment, base.data() + segmentStart, size);
            segment[size] = 0;
            if (!lua_istable(thread, -1))
            {
                lua_settop(thread, top);
                return;
            }

            lua_getfield(thread, -1, segment);
            lua_remove(thread, -2);
            segmentStart = segmentEnd + 1;
        }

        festd::vector<festd::string> names;
        if (lua_istable(thread, -1))
        {
            CollectKeys(thread, lua_gettop(thread), festd::string_view{ prefix }, names);

            // Console globals read through to the VM's globals.
            if (base.empty() && lua_getmetatable(thread, -1))
            {
                lua_getfield(thread, -1, "__index");
                if (lua_istable(thread, -1))
                    CollectKeys(thread, lua_gettop(thread), festd::string_view{ prefix }, names);
            }
        }

        lua_settop(thread, top);

        for (uint32_t index = 1; index < names.size(); ++index)
        {
            for (uint32_t other = index; other > 0 && names[other].compare(names[other - 1]) < 0; --other)
                std::swap(names[other], names[other - 1]);
        }

        for (uint32_t index = 0; index < names.size(); ++index)
        {
            if (index > 0 && names[index] == names[index - 1])
                continue;

            festd::string candidate{ base };
            if (!base.empty())
                candidate += ".";

            candidate.append(names[index].data(), names[index].size());
            candidates.push_back(std::move(candidate));
        }
    }


    bool ScriptHost::DescribeCall(const festd::string_view text, festd::string& result) const
    {
        int32_t depth = 0;
        uint32_t open = text.size();
        while (open > 0)
        {
            const char byte = text.byte_at(open - 1);
            if (byte == ')')
                ++depth;
            else if (byte == '(' && depth-- == 0)
                break;

            --open;
        }

        if (open == 0)
            return false;

        uint32_t start = open - 1;
        while (start > 0 && (IsNameByte(text.byte_at(start - 1)) || text.byte_at(start - 1) == '.'))
            --start;

        const CommandInfo* info = m_commands->GetRegistry().Find(text.substr_ascii(start, open - 1 - start));
        if (info == nullptr)
            return false;

        result.clear();
        AppendSignature(*info, result);
        if (!info->m_description.empty())
        {
            result += " - ";
            result.append(info->m_description.data(), static_cast<uint32_t>(info->m_description.size()));
        }

        return true;
    }


    void ScriptHost::AddArgumentHandler(const Rtti::TypeID command, const festd::ascii_view field, const ArgumentHandler& handler)
    {
        m_handlers.push_back({ command, field, handler });
    }


    const Rtti::Type* ScriptHost::FindComponentType(const festd::string_view name, festd::string& error) const
    {
        Scripting::TypeFilter filter;
        filter.m_kind = "component";
        if (Framework::EntityWorld* world = m_commands->GetWorld().GetWorld())
        {
            filter.m_userData = world;
            filter.m_accept = [](const Rtti::Type& type, const void* userData) {
                auto* entityWorld = const_cast<Framework::EntityWorld*>(static_cast<const Framework::EntityWorld*>(userData));
                return entityWorld->Components().Find(type.m_id) != nullptr;
            };
        }

        return Scripting::FindType(name, error, filter);
    }


    const Rtti::Type* ScriptHost::FindServiceType(const festd::string_view name, festd::string& error) const
    {
        Scripting::TypeFilter filter;
        filter.m_kind = "service";
        if (Framework::EntityWorld* world = m_commands->GetWorld().GetWorld())
        {
            filter.m_userData = world;
            filter.m_accept = [](const Rtti::Type& type, const void* userData) {
                for (const Framework::WorldService* service : static_cast<const Framework::EntityWorld*>(userData)->GetServices())
                {
                    if (service->RTTI_GetDynamicType().m_id == type.m_id)
                        return true;
                }

                return false;
            };
        }

        return Scripting::FindType(name, error, filter);
    }


    void ScriptHost::WriteDeclarations(const CommandRegistry& registry, festd::string& result)
    {
        result.append(kDeclarationHeader.data(), static_cast<uint32_t>(kDeclarationHeader.size()));

        festd::inline_vector<festd::ascii_view, 16> namespaces;
        for (const CommandInfo& info : registry.GetCommands())
        {
            const festd::ascii_view name = ToView(info.m_name);
            const size_t separator = name.find('.');
            if (separator == festd::ascii_view::npos)
            {
                result += "declare function ";
                festd::string signature;
                AppendSignature(info, signature);
                result.append(signature.data(), signature.size());
                result += ": any\n";
                continue;
            }

            const festd::ascii_view space = name.substr(0, separator);
            if (festd::find(namespaces, space) == namespaces.end())
                namespaces.push_back(space);
        }

        for (const HelperDeclaration& helper : kHelperDeclarations)
        {
            if (festd::find(namespaces, helper.m_namespace) == namespaces.end())
                namespaces.push_back(helper.m_namespace);
        }

        for (const festd::ascii_view space : namespaces)
        {
            result += "\ndeclare ";
            result.append(space.data(), static_cast<uint32_t>(space.size()));
            result += ": {\n";
            for (const CommandInfo& info : registry.GetCommands())
            {
                const festd::ascii_view name = ToView(info.m_name);
                if (!name.starts_with(space) || name.size() <= space.size() || name[space.size()] != '.')
                    continue;

                // Nested namespaces are not declared.
                const festd::ascii_view function = name.substr(space.size() + 1);
                if (function.find('.') != festd::ascii_view::npos)
                    continue;

                festd::string signature;
                AppendSignature(info, signature);
                const auto open = static_cast<uint32_t>(name.size());
                result += "    -- ";
                result.append(info.m_description.data(), static_cast<uint32_t>(info.m_description.size()));
                result += "\n    ";
                result.append(function.data(), static_cast<uint32_t>(function.size()));
                result += ": (";
                const festd::ascii_view parameters = festd::ascii_view{ signature.data(), signature.size() }.substr(open + 1);
                result.append(parameters.data(), static_cast<uint32_t>(parameters.size()));
                result += " -> any,\n";
            }

            for (const HelperDeclaration& helper : kHelperDeclarations)
            {
                if (helper.m_namespace != space)
                    continue;

                result += "    ";
                result.append(helper.m_declaration.data(), static_cast<uint32_t>(helper.m_declaration.size()));
                result += ",\n";
            }

            result += "}\n";
        }
    }


    int32_t ScriptHost::InvokeCommand(lua_State* state, const CommandInfo& info, const festd::span<char> message)
    {
        Rtti::Any command;
        festd::string error;
        if (!command.Emplace(*info.m_type))
        {
            CopyMessage(message, Fmt::Format("{}: the command cannot be constructed", info.m_name));
            return -1;
        }

        if (!ReadArguments(state, info, command.GetValue(), error))
        {
            CopyMessage(message, Fmt::Format("{}: {}", info.m_name, error));
            return -1;
        }

        const ScriptRecord* record = FindRecord(m_running);
        RequestOptions options;
        options.m_source = record ? record->m_source : Source::kScript;
        options.m_logsFailure = false;

        const Result result = m_commands->Execute(*info.m_type, *AsCommand(*info.m_type, command.GetValue()), options);
        if (!result.IsSuccess())
        {
            CopyMessage(message, Fmt::Format("{}: {}", info.m_name, result.m_message));
            return -1;
        }

        if (!result.m_output.HasValue())
            return 0;

        Scripting::PushAny(state, result.m_output);
        return 1;
    }


    bool ScriptHost::OpenScriptTransaction(lua_State* state, const festd::span<char> message)
    {
        festd::string_view label;
        if (!ToStringView(state, 1, label) || label.empty())
        {
            CopyMessage(message, "transaction expects a label and a function");
            return false;
        }

        if (m_transactionLabel.IsValid())
        {
            CopyMessage(message, "transactions do not nest");
            return false;
        }

        const ScriptRecord* record = FindRecord(m_running);
        if (record == nullptr)
        {
            CopyMessage(message, "transactions can only be recorded by scripts");
            return false;
        }

        m_transactionLabel = Env::Name{ std::string_view{ label.data(), label.size() } };
        m_commands->BeginTransaction(record->m_source, m_transactionLabel);
        m_vm->SetYieldAllowed(m_running, false);
        return true;
    }


    void ScriptHost::CloseScriptTransaction()
    {
        if (!m_transactionLabel.IsValid())
            return;

        m_transactionLabel = {};
        m_vm->SetYieldAllowed(m_running, true);

        // The rest of the resume records into a step of its own again.
        if (const ScriptRecord* record = FindRecord(m_running))
            m_commands->BeginTransaction(record->m_source, record->m_label);
        else
            m_commands->EndTransaction();
    }


    void ScriptHost::RegisterLibrary(lua_State* state, void* userData)
    {
        ScriptHost& host = *static_cast<ScriptHost*>(userData);
        for (const CommandInfo& info : host.m_commands->GetRegistry().GetCommands())
        {
            const bool isRuntime = festd::to_underlying(info.m_flags & CommandFlags::kRuntime) != 0;
            if (host.m_runtimeCommandsOnly && !isRuntime)
                continue;

            RegisterCommand(state, host, info);
        }

        // Entity values: methods written in the prelude, properties and components read through __index.
        lua_newtable(state);
        lua_pushvalue(state, -1);
        lua_setglobal(state, "__Entity");

        lua_newtable(state);
        lua_pushlightuserdata(state, &host);
        lua_pushvalue(state, -3);
        lua_pushcclosure(state, EntityIndex, "Entity.__index", 2);
        lua_setfield(state, -2, "__index");
        lua_pushcfunction(state, EntityNewIndex, "Entity.__newindex");
        lua_setfield(state, -2, "__newindex");
        lua_pushcfunction(state, EntityEqual, "Entity.__eq");
        lua_setfield(state, -2, "__eq");
        SetHostFunction(state, host, "__tostring", EntityToString);
        lua_pushstring(state, "Entity");
        lua_setfield(state, -2, "__type");
        lua_pushstring(state, "Entity");
        lua_setfield(state, -2, "__metatable");
        lua_setreadonly(state, -1, true);
        lua_setuserdatametatable(state, kEntityTag);
        lua_pop(state, 1);

        lua_pushvalue(state, LUA_GLOBALSINDEX);
        SetHostFunction(state, host, "sel", GetPrimarySelection);
        SetHostFunction(state, host, "__getComponent", GetComponent);
        SetHostFunction(state, host, "__load", Load);
        SetHostFunction(state, host, "__beginTransaction", BeginTransaction);
        SetHostFunction(state, host, "__endTransaction", EndTransaction);
        lua_pop(state, 1);

        PushNamespace(state, "selection");
        SetHostFunction(state, host, "get", GetSelection);
        lua_pop(state, 1);

        PushNamespace(state, "world");
        SetHostFunction(state, host, "entity", FindEntity);
        SetHostFunction(state, host, "find", FindEntities);
        lua_pop(state, 1);
    }


    void ScriptHost::OnBeforeResume(const Scripting::ScriptID script)
    {
        m_running = script;
        const ScriptRecord* record = FindRecord(script);
        if (record == nullptr)
            return;

        if (record->m_source == Source::kConsole)
            m_previousOrigin = ConsoleOriginScope::Exchange(ConsoleOrigin::kOutput);

        m_commands->BeginTransaction(record->m_source, record->m_label);
    }


    void ScriptHost::OnAfterResume(const Scripting::ScriptID script, const Scripting::RunStatus status,
                                   const festd::string_view error)
    {
        m_transactionLabel = {};
        m_commands->EndTransaction();

        ScriptRecord* record = FindRecord(script);
        if (record != nullptr && status != Scripting::RunStatus::kYielded)
        {
            record->m_state = status == Scripting::RunStatus::kFinished ? ScriptState::kFinished : ScriptState::kFailed;
            record->m_error = error;
            if (status == Scripting::RunStatus::kFailed)
                Logger::LogError("{}", error);
            else if (record->m_printsResults)
                PrintResults(script);

            const bool isConsole = record->m_source == Source::kConsole;
            Complete(*record, status == Scripting::RunStatus::kFinished ? m_vm->GetThread(script) : nullptr);
            record = isConsole ? FindRecord(script) : nullptr;
        }

        if (record != nullptr && record->m_source == Source::kConsole)
            ConsoleOriginScope::Exchange(m_previousOrigin);

        m_running = {};

        // Keep the outcome of recent scripts for GetState; drop the oldest finished ones.
        uint32_t finished = 0;
        for (const ScriptRecord& candidate : m_records)
            finished += candidate.m_state != ScriptState::kRunning;

        for (uint32_t index = 0; finished > kMaxRecords && index < m_records.size();)
        {
            if (m_records[index].m_state == ScriptState::kRunning)
            {
                ++index;
                continue;
            }

            m_records.erase(m_records.begin() + index);
            --finished;
        }
    }


    void ScriptHost::PrintResults(const Scripting::ScriptID script)
    {
        lua_State* thread = m_vm->GetThread(script);
        const int32_t count = lua_gettop(thread);
        if (count == 0)
            return;

        lua_getglobal(thread, "__format");
        lua_insert(thread, 1);
        if (lua_pcall(thread, count, 1, 0) != LUA_OK)
        {
            Logger::LogError("{}", "the result cannot be printed");
            lua_settop(thread, 0);
            return;
        }

        festd::string_view text;
        if (ToStringView(thread, -1, text))
            Logger::LogInfo("{}", text);

        lua_settop(thread, 0);
    }


    ScriptHost::ScriptRecord* ScriptHost::FindRecord(const Scripting::ScriptID script)
    {
        for (ScriptRecord& record : m_records)
        {
            if (record.m_script == script)
                return &record;
        }

        return nullptr;
    }


    const ScriptHost::ScriptRecord* ScriptHost::FindRecord(const Scripting::ScriptID script) const
    {
        for (const ScriptRecord& record : m_records)
        {
            if (record.m_script == script)
                return &record;
        }

        return nullptr;
    }


    bool ScriptHost::ReadArguments(lua_State* state, const CommandInfo& info, void* command, festd::string& error)
    {
        festd::inline_vector<const Rtti::FieldInfo*, 16> fields;
        CollectArguments(*info.m_type, fields);
        const festd::span<const Rtti::FieldInfo* const> fieldSpan{ fields.data(), fields.size() };

        if (IsNamedArgumentTable(state, fieldSpan))
        {
            // Fields are read in declaration order, so handlers see the arguments before theirs.
            for (const Rtti::FieldInfo* field : fields)
            {
                char buffer[kMaxNameSize];
                PushView(state, Scripting::GetFieldName(field->m_name, buffer));
                lua_rawget(state, 1);
                const bool isRead = lua_isnil(state, -1) || ReadArgument(state, lua_gettop(state), info, command, *field, error);
                lua_pop(state, 1);
                if (!isRead)
                    return false;
            }

            return true;
        }

        const int32_t count = lua_gettop(state);
        if (count > static_cast<int32_t>(fields.size()))
        {
            error = Fmt::Format("expects at most {} arguments, got {}", fields.size(), count);
            return false;
        }

        for (int32_t index = 1; index <= count; ++index)
        {
            if (lua_isnil(state, index))
                continue;

            if (!ReadArgument(state, index, info, command, *fields[index - 1], error))
                return false;
        }

        return true;
    }


    bool ScriptHost::ReadArgument(lua_State* state, const int32_t index, const CommandInfo& info, void* command,
                                  const Rtti::FieldInfo& field, festd::string& error)
    {
        void* value = field.GetAddress(command);
        festd::string fieldError;
        bool isRead = false;

        const ArgumentHandler* handler = FindHandler(info.m_type->m_id, field.m_name);
        if (handler && handler->m_read)
        {
            isRead = handler->m_read(*this, state, index, value, fieldError);
        }
        else
        {
            const bool isPrepared =
                handler == nullptr || handler->m_prepare == nullptr || handler->m_prepare(*this, command, value, fieldError);
            isRead = isPrepared && Scripting::Read(state, index, *field.m_type, value, fieldError);
        }

        if (isRead)
            return true;

        char buffer[kMaxNameSize];
        error = Fmt::Format("{}: {}", Scripting::GetFieldName(field.m_name, buffer), fieldError);
        return false;
    }


    const ArgumentHandler* ScriptHost::FindHandler(const Rtti::TypeID command, const festd::ascii_view field) const
    {
        for (const HandlerEntry& entry : m_handlers)
        {
            if (entry.m_command == command && entry.m_field == field)
                return &entry.m_handler;
        }

        return nullptr;
    }
} // namespace FE::Commands
