#include <Core/Base/PlatformInclude.h>
#include <Core/IO/BaseIO.h>
#include <Core/IO/FileStream.h>
#include <Core/Logging/Logger.h>
#include <Core/Math/Color.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Core/RTTI/Traversal.h>
#include <Core/Strings/Encoding.h>
#include <Core/Threading/Thread.h>
#include <DevTools/McpServer.h>
#include <Scripting/Marshal.h>
#include <lua.h>
#include <lualib.h>
#include <mutex>

FE_PUSH_MSVC_WARNING(5054)
#include <rapidjson/document.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>
FE_POP_MSVC_WARNING()

// Excluded from unity builds: windows.h macros must not leak into other sources of the module.

namespace FE::Commands
{
    namespace
    {
        constexpr uint32_t kMaxJsonDepth = 16;
        constexpr uint32_t kMaxSchemaDepth = 3;
        constexpr uint32_t kMaxNameSize = 128;
        constexpr uint32_t kDefaultLogLimit = 200;
        constexpr uint32_t kDefaultHistoryLimit = 50;
        constexpr uint32_t kDefaultScreenshotSize = 1024;
        constexpr uint32_t kPipeBufferSize = 64 * 1024;
        constexpr uint32_t kMaxMessageSize = 64 * 1024 * 1024;
        constexpr int32_t kEntityTag = festd::to_underlying(Scripting::UserdataTag::kEntity);
        constexpr festd::ascii_view kLatestProtocol = "2025-06-18";
        constexpr festd::ascii_view kProtocols[] = { "2024-11-05", "2025-03-26", "2025-06-18" };

        constexpr int32_t kParseError = -32700;
        constexpr int32_t kInvalidRequest = -32600;
        constexpr int32_t kMethodNotFound = -32601;
        constexpr int32_t kInvalidParams = -32602;


        struct JsonAllocator final
        {
            static constexpr bool kNeedFree = true;

            void* Malloc(const size_t size)
            {
                return size == 0 ? nullptr : Memory::DefaultAllocate(size);
            }

            void* Realloc(void* original, size_t, const size_t newSize)
            {
                if (newSize == 0)
                {
                    if (original != nullptr)
                        Memory::DefaultFree(original);

                    return nullptr;
                }

                if (original == nullptr)
                    return Memory::DefaultAllocate(newSize);

                return Memory::DefaultReallocate(original, newSize);
            }

            static void Free(void* pointer)
            {
                if (pointer != nullptr)
                    Memory::DefaultFree(pointer);
            }
        };


        using JsonEncoding = rapidjson::UTF8<>;
        using JsonPool = rapidjson::MemoryPoolAllocator<JsonAllocator>;
        using JsonDocument = rapidjson::GenericDocument<JsonEncoding, JsonPool, JsonAllocator>;
        using JsonValue = rapidjson::GenericValue<JsonEncoding, JsonPool>;
        using JsonBuffer = rapidjson::GenericStringBuffer<JsonEncoding, JsonAllocator>;
        using JsonWriter = rapidjson::Writer<JsonBuffer, JsonEncoding, JsonEncoding, JsonAllocator>;


        //! @brief A parsed message; rapidjson's own allocations go through the engine allocator.
        struct JsonInput final
        {
            JsonAllocator m_allocator;
            JsonPool m_pool{ 64 * 1024, &m_allocator };
            JsonDocument m_document{ &m_pool, 1024, &m_allocator };
        };


        struct JsonOutput final
        {
            JsonAllocator m_allocator;
            JsonBuffer m_buffer{ &m_allocator };
            JsonWriter m_writer{ m_buffer, &m_allocator };

            [[nodiscard]] festd::string Take() const
            {
                return festd::string{ m_buffer.GetString(), static_cast<uint32_t>(m_buffer.GetSize()) };
            }
        };


        void WriteString(JsonWriter& writer, const festd::string_view text)
        {
            writer.String(text.data(), static_cast<rapidjson::SizeType>(text.size()));
        }


        void WriteKey(JsonWriter& writer, const char* key)
        {
            writer.Key(key);
        }


        //! @brief The text of a value from a parsed message, e.g. a request id.
        festd::string ToJsonText(const JsonValue& value)
        {
            JsonOutput output;
            value.Accept(output.m_writer);
            return output.Take();
        }


        [[nodiscard]] festd::string_view GetString(const JsonValue* object, const char* key)
        {
            if (object == nullptr || !object->IsObject())
                return {};

            const auto member = object->FindMember(key);
            if (member == object->MemberEnd() || !member->value.IsString())
                return {};

            return festd::string_view{ member->value.GetString(), member->value.GetStringLength() };
        }


        [[nodiscard]] const JsonValue* GetMember(const JsonValue* object, const char* key)
        {
            if (object == nullptr || !object->IsObject())
                return nullptr;

            const auto member = object->FindMember(key);
            return member == object->MemberEnd() || member->value.IsNull() ? nullptr : &member->value;
        }


        [[nodiscard]] uint32_t GetCount(const JsonValue* object, const char* key, const uint32_t fallback)
        {
            const JsonValue* value = GetMember(object, key);
            if (value == nullptr || !value->IsNumber() || value->GetDouble() < 0.0)
                return fallback;

            return static_cast<uint32_t>(Math::Min(value->GetDouble(), 1.0e9));
        }


        void PushJson(lua_State* state, const JsonValue& value, const uint32_t depth)
        {
            if (depth > kMaxJsonDepth)
            {
                lua_pushnil(state);
                return;
            }

            if (value.IsBool())
            {
                lua_pushboolean(state, value.GetBool());
            }
            else if (value.IsNumber())
            {
                lua_pushnumber(state, value.GetDouble());
            }
            else if (value.IsString())
            {
                lua_pushlstring(state, value.GetString(), value.GetStringLength());
            }
            else if (value.IsArray())
            {
                lua_createtable(state, static_cast<int32_t>(value.Size()), 0);
                int32_t index = 1;
                for (const JsonValue& element : value.GetArray())
                {
                    PushJson(state, element, depth + 1);
                    lua_rawseti(state, -2, index++);
                }
            }
            else if (value.IsObject())
            {
                lua_createtable(state, 0, static_cast<int32_t>(value.MemberCount()));
                for (const auto& member : value.GetObject())
                {
                    lua_pushlstring(state, member.name.GetString(), member.name.GetStringLength());
                    PushJson(state, member.value, depth + 1);
                    lua_rawset(state, -3);
                }
            }
            else
            {
                lua_pushnil(state);
            }
        }


        void WriteNumber(JsonWriter& writer, const double number)
        {
            constexpr double kMaxExactInteger = 9007199254740992.0;
            if (!std::isfinite(number))
                writer.Null();
            else if (number == std::floor(number) && std::abs(number) < kMaxExactInteger)
                writer.Int64(static_cast<int64_t>(number));
            else
                writer.Double(number);
        }


        void WriteLua(JsonWriter& writer, lua_State* state, int32_t index, uint32_t depth);


        //! @brief Whether a table is an array of its keys 1..n.
        [[nodiscard]] bool IsArray(lua_State* state, const int32_t table)
        {
            const int32_t length = lua_objlen(state, table);
            int32_t count = 0;
            lua_pushnil(state);
            while (lua_next(state, table) != 0)
            {
                lua_pop(state, 1);
                ++count;
            }

            return count == length && length > 0;
        }


        void WriteTable(JsonWriter& writer, lua_State* state, const int32_t table, const uint32_t depth)
        {
            if (IsArray(state, table))
            {
                writer.StartArray();
                const int32_t length = lua_objlen(state, table);
                for (int32_t index = 1; index <= length; ++index)
                {
                    lua_rawgeti(state, table, index);
                    WriteLua(writer, state, lua_gettop(state), depth + 1);
                    lua_pop(state, 1);
                }

                writer.EndArray();
                return;
            }

            writer.StartObject();
            lua_pushnil(state);
            while (lua_next(state, table) != 0)
            {
                const int32_t keyType = lua_type(state, -2);
                if (keyType == LUA_TSTRING)
                {
                    festd::string_view key;
                    if (Scripting::ToStringView(state, -2, key))
                    {
                        WriteString(writer, key);
                        WriteLua(writer, state, lua_gettop(state), depth + 1);
                    }
                }
                else if (keyType == LUA_TNUMBER)
                {
                    const festd::fixed_string key = Fmt::FixedFormat("{}", lua_tonumber(state, -2));
                    writer.Key(key.data(), key.size());
                    WriteLua(writer, state, lua_gettop(state), depth + 1);
                }

                lua_pop(state, 1);
            }

            writer.EndObject();
        }


        void WriteUserdata(JsonWriter& writer, lua_State* state, const int32_t index)
        {
            Quaternion quaternion;
            if (Scripting::ToQuaternion(state, index, quaternion))
            {
                writer.StartObject();
                WriteKey(writer, "x");
                writer.Double(quaternion.x);
                WriteKey(writer, "y");
                writer.Double(quaternion.y);
                WriteKey(writer, "z");
                writer.Double(quaternion.z);
                WriteKey(writer, "w");
                writer.Double(quaternion.w);
                writer.EndObject();
                return;
            }

            if (lua_touserdatatagged(state, index, kEntityTag) == nullptr)
            {
                writer.String("<userdata>");
                return;
            }

            writer.StartObject();
            for (const char* key : { "uuid", "name" })
            {
                lua_getfield(state, index, key);
                festd::string_view text;
                if (Scripting::ToStringView(state, -1, text))
                {
                    WriteKey(writer, key);
                    WriteString(writer, text);
                }

                lua_pop(state, 1);
            }

            writer.EndObject();
        }


        void WriteLua(JsonWriter& writer, lua_State* state, const int32_t index, const uint32_t depth)
        {
            if (depth > kMaxJsonDepth)
            {
                writer.String("...");
                return;
            }

            switch (lua_type(state, index))
            {
            case LUA_TBOOLEAN:
                writer.Bool(lua_toboolean(state, index) != 0);
                return;

            case LUA_TNUMBER:
                WriteNumber(writer, lua_tonumber(state, index));
                return;

            case LUA_TSTRING:
                {
                    festd::string_view text;
                    if (Scripting::ToStringView(state, index, text))
                        WriteString(writer, text);
                    else
                        writer.String("<text that is not valid UTF-8>");

                    return;
                }

            case LUA_TVECTOR:
                {
                    const float* vector = lua_tovector(state, index);
                    writer.StartObject();
                    WriteKey(writer, "x");
                    writer.Double(vector[0]);
                    WriteKey(writer, "y");
                    writer.Double(vector[1]);
                    WriteKey(writer, "z");
                    writer.Double(vector[2]);
                    writer.EndObject();
                    return;
                }

            case LUA_TTABLE:
                WriteTable(writer, state, lua_absindex(state, index), depth);
                return;

            case LUA_TUSERDATA:
                WriteUserdata(writer, state, lua_absindex(state, index));
                return;

            case LUA_TFUNCTION:
                writer.String("<function>");
                return;

            default:
                writer.Null();
                return;
            }
        }


        template<class T>
        [[nodiscard]] bool IsType(const Rtti::Type& type)
        {
            return type.m_id == Rtti::GetTypeID<T>();
        }


        void WriteNumberProperties(JsonWriter& writer, const festd::span<const char* const> names)
        {
            writer.StartObject();
            WriteKey(writer, "type");
            writer.String("object");
            WriteKey(writer, "properties");
            writer.StartObject();
            for (const char* name : names)
            {
                writer.Key(name);
                writer.StartObject();
                WriteKey(writer, "type");
                writer.String("number");
                writer.EndObject();
            }

            writer.EndObject();
            writer.EndObject();
        }


        bool WriteMathSchema(JsonWriter& writer, const Rtti::Type& type)
        {
            constexpr const char* kXYZ[] = { "x", "y", "z" };
            constexpr const char* kXYZW[] = { "x", "y", "z", "w" };
            constexpr const char* kXY[] = { "x", "y" };
            constexpr const char* kRGBA[] = { "r", "g", "b", "a" };

            if (IsType<Vector3>(type) || IsType<PackedVector3F>(type))
            {
                WriteNumberProperties(writer, kXYZ);
            }
            else if (IsType<Quaternion>(type) || IsType<Vector4>(type))
            {
                WriteNumberProperties(writer, kXYZW);
            }
            else if (IsType<Vector2>(type) || IsType<Vector2Int>(type) || IsType<Vector2UInt>(type))
            {
                WriteNumberProperties(writer, kXY);
            }
            else if (IsType<Color4F>(type))
            {
                WriteNumberProperties(writer, kRGBA);
            }
            else if (IsType<Transform>(type))
            {
                writer.StartObject();
                WriteKey(writer, "type");
                writer.String("object");
                WriteKey(writer, "properties");
                writer.StartObject();
                WriteKey(writer, "translation");
                WriteNumberProperties(writer, kXYZ);
                WriteKey(writer, "rotation");
                WriteNumberProperties(writer, kXYZW);
                WriteKey(writer, "scale");
                writer.StartObject();
                WriteKey(writer, "type");
                writer.String("number");
                writer.EndObject();
                writer.EndObject();
                writer.EndObject();
            }
            else
            {
                return false;
            }

            return true;
        }


        [[nodiscard]] bool IsArgumentField(const Rtti::FieldInfo& field)
        {
            constexpr auto kExcluded = Rtti::FieldFlags::kStatic | Rtti::FieldFlags::kTransient | Rtti::FieldFlags::kPointer;
            return festd::to_underlying(field.m_flags & kExcluded) == 0;
        }


        void WriteSchema(JsonWriter& writer, const Rtti::Type& type, uint32_t depth);


        void WriteProperties(JsonWriter& writer, const Rtti::Type& type, const uint32_t depth)
        {
            for (const Rtti::TypeID baseID : type.m_baseTypes)
            {
                if (const Rtti::Type* base = Rtti::TypeRegistry::FindType(baseID))
                    WriteProperties(writer, *base, depth);
            }

            for (const Rtti::FieldInfo& field : type.m_fields)
            {
                if (!IsArgumentField(field))
                    continue;

                char buffer[kMaxNameSize];
                const festd::ascii_view name = Scripting::GetFieldName(field.m_name, buffer);
                writer.Key(name.data(), static_cast<rapidjson::SizeType>(name.size()));
                WriteSchema(writer, *field.m_type, depth + 1);
            }
        }


        void WriteSchema(JsonWriter& writer, const Rtti::Type& type, const uint32_t depth)
        {
            if (WriteMathSchema(writer, type))
                return;

            writer.StartObject();
            switch (type.m_shape)
            {
            case Rtti::TypeShape::kScalar:
                {
                    const Rtti::ScalarKind kind = type.TryGetShape<Rtti::ScalarShape>()->m_kind;
                    WriteKey(writer, "type");
                    if (kind == Rtti::ScalarKind::kBool)
                        writer.String("boolean");
                    else if (kind == Rtti::ScalarKind::kFloat)
                        writer.String("number");
                    else
                        writer.String("integer");

                    break;
                }

            case Rtti::TypeShape::kEnum:
                WriteKey(writer, "type");
                writer.String("string");
                WriteKey(writer, "enum");
                writer.StartArray();
                for (const festd::ascii_view name : type.m_enumNames)
                {
                    const bool hasPrefix = name.size() > 1 && name[0] == 'k' && ASCII::IsUpper(name[1]);
                    const festd::ascii_view scriptName = hasPrefix ? name.substr(1) : name;
                    writer.String(scriptName.data(), static_cast<rapidjson::SizeType>(scriptName.size()));
                }

                writer.EndArray();
                break;

            case Rtti::TypeShape::kString:
                WriteKey(writer, "type");
                writer.String("string");
                break;

            case Rtti::TypeShape::kHandle:
                WriteKey(writer, "type");
                writer.String("string");
                WriteKey(writer, "description");
                writer.String("UUID; entity arguments also take entity names, type arguments type names such as \"Transform\"");
                break;

            case Rtti::TypeShape::kFixedArray:
            case Rtti::TypeShape::kSequence:
                WriteKey(writer, "type");
                writer.String("array");
                WriteKey(writer, "items");
                WriteSchema(writer, *Rtti::GetElementType(type), depth + 1);
                break;

            case Rtti::TypeShape::kStruct:
                WriteKey(writer, "type");
                writer.String("object");
                if (depth < kMaxSchemaDepth)
                {
                    WriteKey(writer, "properties");
                    writer.StartObject();
                    WriteProperties(writer, type, depth);
                    writer.EndObject();
                }

                break;

            case Rtti::TypeShape::kVariant:
            case Rtti::TypeShape::kDynamic:
            case Rtti::TypeShape::kOpaque:
                WriteKey(writer, "description");
                writer.String("Any value; struct values name their type in a \"type\" field");
                break;
            }

            writer.EndObject();
        }


        [[nodiscard]] festd::ascii_view GetSourceName(const Source source)
        {
            switch (source)
            {
            case Source::kUi:
                return "ui";
            case Source::kConsole:
                return "console";
            case Source::kScript:
                return "script";
            case Source::kKeyBinding:
                return "keyBinding";
            case Source::kAgent:
                return "agent";
            case Source::kTest:
                return "test";
            }

            return "unknown";
        }


        [[nodiscard]] festd::ascii_view GetSeverityName(const Logger::Severity severity)
        {
            switch (severity)
            {
            case Logger::Severity::kTrace:
                return "trace";
            case Logger::Severity::kDebug:
                return "debug";
            case Logger::Severity::kInfo:
                return "info";
            case Logger::Severity::kWarning:
                return "warning";
            case Logger::Severity::kError:
                return "error";
            case Logger::Severity::kCritical:
                return "critical";
            }

            return "info";
        }


        [[nodiscard]] Logger::Severity ParseSeverity(const festd::string_view name)
        {
            constexpr Logger::Severity kSeverities[] = { Logger::Severity::kTrace, Logger::Severity::kDebug,
                                                         Logger::Severity::kInfo,  Logger::Severity::kWarning,
                                                         Logger::Severity::kError, Logger::Severity::kCritical };
            for (const Logger::Severity severity : kSeverities)
            {
                if (name == festd::string_view{ GetSeverityName(severity) })
                    return severity;
            }

            return Logger::Severity::kTrace;
        }


        void AppendBase64(const festd::span<const std::byte> bytes, festd::string& result)
        {
            constexpr char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
            for (uint32_t index = 0; index < bytes.size(); index += 3)
            {
                const uint32_t remaining = static_cast<uint32_t>(bytes.size()) - index;
                uint32_t block = static_cast<uint32_t>(bytes[index]) << 16;
                if (remaining > 1)
                    block |= static_cast<uint32_t>(bytes[index + 1]) << 8;

                if (remaining > 2)
                    block |= static_cast<uint32_t>(bytes[index + 2]);

                result += kAlphabet[(block >> 18) & 63];
                result += kAlphabet[(block >> 12) & 63];
                result += remaining > 1 ? kAlphabet[(block >> 6) & 63] : '=';
                result += remaining > 2 ? kAlphabet[block & 63] : '=';
            }
        }


        struct ToolDescription final
        {
            const char* m_name;
            const char* m_description;
            const char* m_schema;
        };


        constexpr ToolDescription kTools[] = {
            { "list_commands",
              "List the editor commands with their descriptions and the JSON Schema of their arguments. Every edit of the world "
              "is a command and is undoable.",
              R"({"type":"object","properties":{"filter":{"type":"string","description":"Substring of the command names to list"}}})" },
            { "execute_command",
              "Execute an editor command, e.g. entity.create or component.set, as one undo step. Arguments are named like the "
              "command's argument fields; component.set takes the component name (\"Transform\"), a path inside it "
              "(\"local\") and a value whose object fields replace only the fields they name.",
              R"({"type":"object","properties":{"name":{"type":"string"},"arguments":{"type":"object"}},"required":["name"]})" },
            { "run_script",
              "Run Luau in the editor's development environment, where every command is a function (entity.create(...)), "
              "sel() is the selected entity and world.find({ with = { \"Mesh\" } }) finds entities. Each run until it waits "
              "is one undo step. Returns the values the script returns and what it prints.",
              R"({"type":"object","properties":{"source":{"type":"string"}},"required":["source"]})" },
            { "query_world",
              "List entities with their UUIDs, names, parents and component values, without changing anything.",
              R"({"type":"object","properties":{"filter":{"type":"object","properties":{"with":{"type":"array","items":{"type":"string"}},"name":{"type":"string"},"active":{"type":"boolean"}}},"components":{"type":"array","items":{"type":"string"},"description":"Component names to include; all when omitted"}}})" },
            { "get_log",
              "Read the newest log messages, including the output of commands and scripts.",
              R"({"type":"object","properties":{"since":{"type":"integer","description":"Sequence number of the last message already read"},"minSeverity":{"type":"string","enum":["trace","debug","info","warning","error","critical"]},"limit":{"type":"integer"}}})" },
            { "screenshot",
              "Capture the editor viewport as a PNG image; games cannot capture their window.",
              R"({"type":"object","properties":{"maxSize":{"type":"integer","description":"Largest width or height in pixels; 1024 by default"}}})" },
            { "undo", "Undo the last steps of the history.", R"({"type":"object","properties":{"steps":{"type":"integer"}}})" },
            { "redo", "Redo undone steps of the history.", R"({"type":"object","properties":{"steps":{"type":"integer"}}})" },
            { "get_history",
              "List the newest steps of the undo history and whether the world has unsaved changes.",
              R"({"type":"object","properties":{"limit":{"type":"integer"}}})" },
        };


        void WriteResponseStart(JsonWriter& writer, const festd::string_view requestID)
        {
            writer.StartObject();
            WriteKey(writer, "jsonrpc");
            writer.String("2.0");
            WriteKey(writer, "id");
            writer.RawValue(requestID.data(), requestID.size(), rapidjson::kNumberType);
            WriteKey(writer, "result");
        }


        festd::string MakeError(const festd::string_view requestID, const int32_t code, const festd::string_view message)
        {
            JsonOutput output;
            JsonWriter& writer = output.m_writer;
            writer.StartObject();
            WriteKey(writer, "jsonrpc");
            writer.String("2.0");
            WriteKey(writer, "id");
            writer.RawValue(requestID.data(), requestID.size(), rapidjson::kNumberType);
            WriteKey(writer, "error");
            writer.StartObject();
            WriteKey(writer, "code");
            writer.Int(code);
            WriteKey(writer, "message");
            WriteString(writer, message);
            writer.EndObject();
            writer.EndObject();
            return output.Take();
        }


        //! @brief A tools/call result whose content is one text block.
        festd::string MakeToolResult(const festd::string_view requestID, const festd::string_view text, const bool isError)
        {
            JsonOutput output;
            JsonWriter& writer = output.m_writer;
            WriteResponseStart(writer, requestID);
            writer.StartObject();
            WriteKey(writer, "content");
            writer.StartArray();
            writer.StartObject();
            WriteKey(writer, "type");
            writer.String("text");
            WriteKey(writer, "text");
            WriteString(writer, text);
            writer.EndObject();
            writer.EndArray();
            WriteKey(writer, "isError");
            writer.Bool(isError);
            writer.EndObject();
            writer.EndObject();
            return output.Take();
        }
    } // namespace


    struct McpServer::Transport final
    {
        McpServer* m_server = nullptr;
        HANDLE m_stopEvent = nullptr;
        HANDLE m_outgoingEvent = nullptr;
        Threading::Thread m_thread;

        ~Transport()
        {
            if (m_stopEvent)
                SetEvent(m_stopEvent);

            m_thread.Join();
            if (m_stopEvent)
                CloseHandle(m_stopEvent);

            if (m_outgoingEvent)
                CloseHandle(m_outgoingEvent);
        }

        void Run();
        bool Serve(HANDLE pipe);
        //! @brief Write the queued replies; false when the client disconnected or the server stops.
        bool WriteOutgoing(HANDLE pipe, HANDLE writeEvent);
        //! @brief Wait for overlapped I/O or the stop event; a stop cancels the I/O and waits until it is reaped.
        bool WaitForIo(HANDLE pipe, OVERLAPPED& io, HANDLE event, DWORD& transferred) const;
    };


    void McpServer::Transport::Run()
    {
        const Str::Utf8ToUtf16 pipeName{ m_server->m_pipeName.data(), m_server->m_pipeName.size() };
        const HANDLE connectEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        bool isFirstInstance = true;
        while (WaitForSingleObject(m_stopEvent, 0) != WAIT_OBJECT_0)
        {
            DWORD openMode = PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED;
            if (isFirstInstance)
                openMode |= FILE_FLAG_FIRST_PIPE_INSTANCE;

            isFirstInstance = false;
            const HANDLE pipe = CreateNamedPipeW(pipeName.ToWideString(),
                                                 openMode,
                                                 PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                                                 1,
                                                 kPipeBufferSize,
                                                 kPipeBufferSize,
                                                 0,
                                                 nullptr);
            if (pipe == INVALID_HANDLE_VALUE)
            {
                Logger::LogError("MCP: cannot create the pipe {} ({})", m_server->m_pipeName, GetLastError());
                break;
            }

            OVERLAPPED connect = {};
            connect.hEvent = connectEvent;
            ResetEvent(connectEvent);
            const DWORD error = ConnectNamedPipe(pipe, &connect) ? ERROR_SUCCESS : GetLastError();
            bool isConnected = error == ERROR_SUCCESS || error == ERROR_PIPE_CONNECTED;
            if (error == ERROR_IO_PENDING)
            {
                const HANDLE waits[] = { connectEvent, m_stopEvent };
                if (WaitForMultipleObjects(2, waits, FALSE, INFINITE) != WAIT_OBJECT_0)
                {
                    CancelIoEx(pipe, &connect);
                    CloseHandle(pipe);
                    break;
                }

                DWORD transferred = 0;
                isConnected = GetOverlappedResult(pipe, &connect, &transferred, FALSE) != FALSE;
            }

            const bool keepsServing = !isConnected || Serve(pipe);
            DisconnectNamedPipe(pipe);
            CloseHandle(pipe);
            if (!keepsServing)
                break;
        }

        CloseHandle(connectEvent);
    }


    bool McpServer::Transport::Serve(const HANDLE pipe)
    {
        // Replies to an earlier client must not reach this one, including those of calls that complete later.
        {
            std::lock_guard lock{ m_server->m_lock };
            m_server->m_outgoing.clear();
            m_server->m_connection.fetch_add(1);
        }

        const HANDLE readEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        const HANDLE writeEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        const auto closeEvents = festd::defer([readEvent, writeEvent] {
            CloseHandle(readEvent);
            CloseHandle(writeEvent);
        });

        festd::vector<char> pending;
        char buffer[4096];
        OVERLAPPED read = {};
        bool isReading = false;
        bool isAuthenticated = false;
        while (true)
        {
            if (!isReading)
            {
                read = {};
                read.hEvent = readEvent;
                ResetEvent(readEvent);
                if (!ReadFile(pipe, buffer, sizeof(buffer), nullptr, &read) && GetLastError() != ERROR_IO_PENDING)
                    return true;

                isReading = true;
            }

            const HANDLE waits[] = { readEvent, m_outgoingEvent, m_stopEvent };
            const DWORD signaled = WaitForMultipleObjects(3, waits, FALSE, INFINITE);
            if (signaled == WAIT_OBJECT_0 + 2)
            {
                DWORD ignored = 0;
                CancelIoEx(pipe, &read);
                GetOverlappedResult(pipe, &read, &ignored, TRUE);
                return false;
            }

            if (signaled == WAIT_OBJECT_0 + 1)
            {
                ResetEvent(m_outgoingEvent);
                if (isAuthenticated && !WriteOutgoing(pipe, writeEvent))
                {
                    DWORD ignored = 0;
                    CancelIoEx(pipe, &read);
                    GetOverlappedResult(pipe, &read, &ignored, TRUE);
                    return WaitForSingleObject(m_stopEvent, 0) != WAIT_OBJECT_0;
                }

                continue;
            }

            DWORD byteCount = 0;
            isReading = false;
            if (!GetOverlappedResult(pipe, &read, &byteCount, FALSE) || byteCount == 0)
                return true;

            pending.insert(pending.end(), buffer, buffer + byteCount);
            if (pending.size() > kMaxMessageSize)
                return true;

            uint32_t start = 0;
            for (uint32_t index = 0; index < pending.size(); ++index)
            {
                if (pending[index] != '\n')
                    continue;

                uint32_t end = index;
                if (end > start && pending[end - 1] == '\r')
                    --end;

                const festd::string_view line{ pending.data() + start, end - start };
                start = index + 1;
                if (!UTF8::IsValid(line.data(), line.size()))
                    return true;

                // The first line proves that the client read the instance file.
                if (!isAuthenticated)
                {
                    if (line != festd::string_view{ m_server->m_token })
                        return true;

                    isAuthenticated = true;
                    continue;
                }

                if (!line.strip().empty())
                    m_server->Receive(line);
            }

            pending.erase(pending.begin(), pending.begin() + start);
        }
    }


    bool McpServer::Transport::WriteOutgoing(const HANDLE pipe, const HANDLE writeEvent)
    {
        festd::string message;
        while (m_server->TakeOutgoing(message))
        {
            message += '\n';
            OVERLAPPED write = {};
            write.hEvent = writeEvent;
            ResetEvent(writeEvent);
            DWORD written = 0;
            const bool isStarted =
                WriteFile(pipe, message.data(), message.size(), nullptr, &write) || GetLastError() == ERROR_IO_PENDING;
            if (!isStarted || !WaitForIo(pipe, write, writeEvent, written) || written != message.size())
                return false;
        }

        return true;
    }


    bool McpServer::Transport::WaitForIo(const HANDLE pipe, OVERLAPPED& io, const HANDLE event, DWORD& transferred) const
    {
        // A client that stops reading must not keep the server from stopping.
        const HANDLE waits[] = { event, m_stopEvent };
        if (WaitForMultipleObjects(2, waits, FALSE, INFINITE) != WAIT_OBJECT_0)
        {
            CancelIoEx(pipe, &io);
            GetOverlappedResult(pipe, &io, &transferred, TRUE);
            return false;
        }

        return GetOverlappedResult(pipe, &io, &transferred, FALSE) != FALSE;
    }


    bool McpHost::BeginScreenshot(uint32_t, festd::string& error)
    {
        error = "this application has no viewport to capture";
        return false;
    }


    AsyncStatus McpHost::PollScreenshot(festd::vector<std::byte>&, festd::string& error)
    {
        error = "this application has no viewport to capture";
        return AsyncStatus::kFailed;
    }


    McpServer::McpServer(ScriptHost& scripts, const McpServerDesc& desc)
        : m_scripts(&scripts)
        , m_desc(desc)
    {
    }


    McpServer::~McpServer()
    {
        Stop();
    }


    bool McpServer::Start(festd::string& error)
    {
        if (m_desc.m_instanceDirectory.empty())
        {
            error = "the server has no instance directory";
            return false;
        }

        const uint32_t processID = GetCurrentProcessId();
        const festd::fixed_string first = Fmt::FixedFormat("{}", Uuid::Random());
        const festd::fixed_string second = Fmt::FixedFormat("{}", Uuid::Random());
        m_token.clear();
        for (const festd::fixed_string& part : { first, second })
        {
            for (uint32_t index = 0; index < part.size(); ++index)
            {
                if (part.byte_at(index) != '-')
                    m_token += ASCII::ToLower(part.byte_at(index));
            }
        }

        m_pipeName = Fmt::Format("\\\\.\\pipe\\ferrum-mcp-{}-{}", processID, m_token.substr_ascii(0, 8));

        IO::Directory::Create(m_desc.m_instanceDirectory);
        m_instanceFile = m_desc.m_instanceDirectory / Fmt::FixedFormat("{}.json", processID);

        JsonOutput output;
        JsonWriter& writer = output.m_writer;
        writer.StartObject();
        WriteKey(writer, "pid");
        writer.Uint(processID);
        WriteKey(writer, "pipe");
        WriteString(writer, m_pipeName);
        WriteKey(writer, "token");
        WriteString(writer, m_token);
        WriteKey(writer, "name");
        WriteString(writer, m_desc.m_name);
        WriteKey(writer, "project");
        const IO::Path projectFile = IO::GetAbsolutePath(m_desc.m_projectFile);
        WriteString(writer, festd::string_view{ projectFile.data(), projectFile.size() });
        writer.EndObject();

        const festd::string text = output.Take();
        const bool isWritten = IO::WriteFileAtomically(m_instanceFile, [&text](IO::FileStream& stream) {
            return stream.WriteFromBuffer(text.data(), text.size()) == text.size();
        });

        if (!isWritten)
        {
            error = Fmt::Format("cannot write '{}'", m_instanceFile);
            return false;
        }

        m_transport = festd::make_unique<Transport>();
        m_transport->m_server = this;
        m_transport->m_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        m_transport->m_outgoingEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        Transport* transport = m_transport.get();
        m_transport->m_thread.Start("MCP", [transport] {
            transport->Run();
        });

        Logger::LogInfo("MCP server listening; `ferrum mcp` finds it through {}", m_instanceFile);
        return true;
    }


    void McpServer::Stop()
    {
        m_transport.reset();
        RemoveInstanceFile();
    }


    void McpServer::Receive(const festd::string_view message)
    {
        std::lock_guard lock{ m_lock };
        m_incoming.push_back({ m_connection.load(), festd::string{ message } });
    }


    void McpServer::Process()
    {
        festd::vector<Message> incoming;
        {
            std::lock_guard lock{ m_lock };
            incoming.swap(m_incoming);
        }

        for (const Message& message : incoming)
        {
            m_replyConnection = message.m_connection;
            Handle(message.m_text);
        }

        if (!m_screenshotCall.empty())
            FinishScreenshot();
    }


    bool McpServer::TakeOutgoing(festd::string& message)
    {
        std::lock_guard lock{ m_lock };
        if (m_outgoing.empty())
            return false;

        message = std::move(m_outgoing.front());
        m_outgoing.erase(m_outgoing.begin());
        return true;
    }


    void McpServer::BeforeWorldUpdate(Framework::EntityWorld&)
    {
        Process();
    }


    bool McpServer::ReadInstanceFile(const IO::Path& path, McpInstanceInfo& result)
    {
        auto file = IO::FileStream::Open(path, IO::OpenMode::kReadOnly);
        if (!file || (*file)->Length() > 64 * 1024)
            return false;

        festd::vector<char> text(static_cast<uint32_t>((*file)->Length()));
        if ((*file)->ReadToBuffer(text.data(), text.size()) != text.size())
            return false;

        JsonInput input;
        input.m_document.Parse(text.data(), text.size());
        if (input.m_document.HasParseError() || !input.m_document.IsObject())
            return false;

        const festd::string_view pipe = GetString(&input.m_document, "pipe");
        const festd::string_view secret = GetString(&input.m_document, "token");
        const festd::string_view project = GetString(&input.m_document, "project");
        const JsonValue* pid = GetMember(&input.m_document, "pid");
        if (pipe.empty() || secret.empty() || pid == nullptr || !pid->IsUint())
            return false;

        result.m_pipeName = pipe;
        result.m_token = secret;
        result.m_processID = pid->GetUint();
        result.m_projectFile = project;
        return true;
    }


    void McpServer::Handle(const festd::string_view message)
    {
        JsonInput input;
        JsonDocument& document = input.m_document;
        document.Parse(message.data(), message.size());
        if (document.HasParseError())
        {
            Send(MakeError("null", kParseError, "Parse error"));
            return;
        }

        if (!document.IsObject())
        {
            Send(MakeError("null", kInvalidRequest, "Expected a JSON-RPC request object"));
            return;
        }

        const JsonValue* id = GetMember(&document, "id");
        const festd::string requestID = id ? ToJsonText(*id) : festd::string{};
        const festd::string_view method = GetString(&document, "method");
        const JsonValue* params = GetMember(&document, "params");
        const bool isNotification = id == nullptr;
        if (isNotification)
            return;

        if (method == "initialize")
        {
            const festd::string_view requested = GetString(params, "protocolVersion");
            festd::ascii_view version = kLatestProtocol;
            for (const festd::ascii_view supported : kProtocols)
            {
                if (requested == festd::string_view{ supported })
                    version = supported;
            }

            JsonOutput output;
            JsonWriter& writer = output.m_writer;
            WriteResponseStart(writer, requestID);
            writer.StartObject();
            WriteKey(writer, "protocolVersion");
            writer.String(version.data(), static_cast<rapidjson::SizeType>(version.size()));
            WriteKey(writer, "capabilities");
            writer.StartObject();
            WriteKey(writer, "tools");
            writer.StartObject();
            WriteKey(writer, "listChanged");
            writer.Bool(false);
            writer.EndObject();
            writer.EndObject();
            WriteKey(writer, "serverInfo");
            writer.StartObject();
            WriteKey(writer, "name");
            WriteString(writer, m_desc.m_name);
            WriteKey(writer, "version");
            WriteString(writer, m_desc.m_version);
            writer.EndObject();
            WriteKey(writer, "instructions");
            writer.String("Ferrum editor or development game. Inspect the world with query_world and, in the editor, screenshot; "
                          "change it with execute_command or run_script (Luau), and check results with get_log. Every edit is an "
                          "undoable step in the history; the editor saves with execute_command world.save. Games offer only "
                          "runtime commands, e.g. rendering.set, rendering.stats and camera.place.");
            writer.EndObject();
            writer.EndObject();
            Send(output.Take());
            return;
        }

        if (method == "ping")
        {
            JsonOutput output;
            WriteResponseStart(output.m_writer, requestID);
            output.m_writer.StartObject();
            output.m_writer.EndObject();
            output.m_writer.EndObject();
            Send(output.Take());
            return;
        }

        if (method == "tools/list")
        {
            JsonOutput output;
            JsonWriter& writer = output.m_writer;
            WriteResponseStart(writer, requestID);
            writer.StartObject();
            WriteKey(writer, "tools");
            writer.StartArray();
            for (const ToolDescription& tool : kTools)
            {
                writer.StartObject();
                WriteKey(writer, "name");
                writer.String(tool.m_name);
                WriteKey(writer, "description");
                writer.String(tool.m_description);
                WriteKey(writer, "inputSchema");
                writer.RawValue(tool.m_schema, strlen(tool.m_schema), rapidjson::kObjectType);
                writer.EndObject();
            }

            writer.EndArray();
            writer.EndObject();
            writer.EndObject();
            Send(output.Take());
            return;
        }

        if (method == "tools/call")
        {
            const festd::string_view tool = GetString(params, "name");
            if (tool.empty())
            {
                Send(MakeError(requestID, kInvalidParams, "tools/call names a tool"));
                return;
            }

            CallTool(requestID, tool, GetMember(params, "arguments"));
            return;
        }

        Send(MakeError(requestID, kMethodNotFound, Fmt::Format("Unknown method '{}'", method)));
    }


    void McpServer::CallTool(const festd::string_view requestID, const festd::string_view tool, const void* argumentsValue)
    {
        const auto* arguments = static_cast<const JsonValue*>(argumentsValue);
        CommandHost& commands = m_scripts->GetCommands();

        if (tool == "list_commands")
        {
            const festd::string_view filter = GetString(arguments, "filter");
            JsonOutput output;
            JsonWriter& writer = output.m_writer;
            writer.StartArray();
            for (const CommandInfo& info : commands.GetRegistry().GetCommands())
            {
                const festd::string_view name{ festd::ascii_view{ info.m_name } };
                if (!filter.empty() && name.find(filter) == name.end())
                    continue;

                writer.StartObject();
                WriteKey(writer, "name");
                WriteString(writer, name);
                WriteKey(writer, "description");
                writer.String(info.m_description.data(), static_cast<rapidjson::SizeType>(info.m_description.size()));
                WriteKey(writer, "undoable");
                writer.Bool(festd::to_underlying(info.m_flags & CommandFlags::kNoHistory) == 0);
                WriteKey(writer, "arguments");
                writer.StartObject();
                WriteKey(writer, "type");
                writer.String("object");
                WriteKey(writer, "properties");
                writer.StartObject();
                WriteProperties(writer, *info.m_type, 0);
                writer.EndObject();
                writer.EndObject();
                writer.EndObject();
            }

            writer.EndArray();
            Send(MakeToolResult(requestID, output.Take(), false));
            return;
        }

        const bool isCommand = tool == "execute_command";
        const bool isScript = tool == "run_script";
        const bool isWorldQuery = tool == "query_world";
        if (isCommand || isScript || isWorldQuery)
        {
            festd::string source;
            festd::string label;
            const JsonValue* scriptArguments[2] = {};
            int32_t argumentCount = 0;
            if (isCommand)
            {
                const festd::string_view name = GetString(arguments, "name");
                if (commands.GetRegistry().Find(festd::ascii_view{ name.data(), name.size() }) == nullptr)
                {
                    Send(MakeToolResult(requestID, Fmt::Format("Unknown command '{}'; list_commands lists them", name), true));
                    return;
                }

                const JsonValue* commandArguments = GetMember(arguments, "arguments");
                const bool hasArguments = commandArguments && commandArguments->IsObject() && commandArguments->MemberCount() > 0;
                source = hasArguments ? Fmt::Format("local arguments = ... return {}(arguments)", name)
                                      : Fmt::Format("return {}()", name);
                label = Fmt::Format("MCP: {}", name);
                scriptArguments[0] = commandArguments;
                argumentCount = hasArguments ? 1 : 0;
            }
            else if (isScript)
            {
                source = GetString(arguments, "source");
                label = "MCP: script";
            }
            else
            {
                source = "return __queryWorld(...)";
                label = "MCP: query";
                scriptArguments[0] = GetMember(arguments, "filter");
                scriptArguments[1] = GetMember(arguments, "components");
                argumentCount = 2;
            }

            const uint64_t call = m_nextCall++;
            m_calls.push_back({ call, festd::string{ requestID }, m_replyConnection });

            ScriptRunOptions options;
            options.m_name = label;
            options.m_source = Source::kAgent;
            options.m_capturesOutput = true;
            options.m_pushArguments = [&scriptArguments, argumentCount](lua_State* thread) {
                for (int32_t index = 0; index < argumentCount; ++index)
                {
                    if (scriptArguments[index])
                        PushJson(thread, *scriptArguments[index], 0);
                    else
                        lua_pushnil(thread);
                }

                return argumentCount;
            };
            options.m_onCompleted = [this, call, isWorldQuery](lua_State* thread,
                                                               const ScriptState state,
                                                               const festd::string_view error,
                                                               const festd::string_view output) {
                CompleteScript(call, thread, state, error, output, isWorldQuery);
            };

            festd::string error;
            if (!m_scripts->Run(source, std::move(options), error).IsValid())
            {
                festd::erase_if(m_calls, [call](const PendingCall& pending) {
                    return pending.m_call == call;
                });
                Send(MakeToolResult(requestID, error, true));
            }

            return;
        }

        if (tool == "get_log")
        {
            if (m_desc.m_log == nullptr)
            {
                Send(MakeToolResult(requestID, "this application keeps no log", true));
                return;
            }

            const JsonValue* since = GetMember(arguments, "since");
            const uint64_t sequence = since && since->IsNumber() ? static_cast<uint64_t>(Math::Max(since->GetDouble(), 0.0)) : 0;
            const Logger::Severity minimum = ParseSeverity(GetString(arguments, "minSeverity"));
            const uint32_t limit = GetCount(arguments, "limit", kDefaultLogLimit);

            festd::vector<ConsoleEntry> entries;
            const uint64_t newest = m_desc.m_log->CopySince(sequence, entries);
            festd::erase_if(entries, [minimum](const ConsoleEntry& entry) {
                return entry.m_severity < minimum;
            });

            const uint32_t first = entries.size() > limit ? entries.size() - limit : 0;
            JsonOutput output;
            JsonWriter& writer = output.m_writer;
            writer.StartObject();
            WriteKey(writer, "next");
            writer.Uint64(newest);
            WriteKey(writer, "messages");
            writer.StartArray();
            for (uint32_t index = first; index < entries.size(); ++index)
            {
                const ConsoleEntry& entry = entries[index];
                const festd::ascii_view severity = GetSeverityName(entry.m_severity);
                writer.StartObject();
                WriteKey(writer, "sequence");
                writer.Uint64(entry.m_sequence);
                WriteKey(writer, "severity");
                writer.String(severity.data(), static_cast<rapidjson::SizeType>(severity.size()));
                WriteKey(writer, "text");
                WriteString(writer, entry.m_text);
                writer.EndObject();
            }

            writer.EndArray();
            writer.EndObject();
            Send(MakeToolResult(requestID, output.Take(), false));
            return;
        }

        if (tool == "screenshot")
        {
            festd::string error;
            if (!m_screenshotCall.empty())
            {
                Send(MakeToolResult(requestID, "a screenshot is already being captured", true));
                return;
            }

            const uint32_t maxSize = GetCount(arguments, "maxSize", kDefaultScreenshotSize);
            if (m_desc.m_host == nullptr || !m_desc.m_host->BeginScreenshot(Math::Max(maxSize, 16u), error))
            {
                const festd::string_view message =
                    error.empty() ? festd::string_view{ "screenshots are not available" } : festd::string_view{ error };
                Send(MakeToolResult(requestID, message, true));
                return;
            }

            m_screenshotCall = requestID;
            m_screenshotConnection = m_replyConnection;
            return;
        }

        if (tool == "undo" || tool == "redo")
        {
            const bool isUndo = tool == "undo";
            const uint32_t steps = Math::Max(GetCount(arguments, "steps", 1), 1u);
            uint32_t done = 0;
            festd::string error;
            for (; done < steps; ++done)
            {
                const Result result = isUndo ? commands.Undo() : commands.Redo();
                if (result.IsSuccess())
                    continue;

                error = result.m_message;
                break;
            }

            JsonOutput output;
            output.m_writer.StartObject();
            WriteKey(output.m_writer, isUndo ? "undone" : "redone");
            output.m_writer.Uint(done);
            if (!error.empty())
            {
                WriteKey(output.m_writer, "error");
                WriteString(output.m_writer, error);
            }

            output.m_writer.EndObject();
            Send(MakeToolResult(requestID, output.Take(), done == 0));
            return;
        }

        if (tool == "get_history")
        {
            const History& history = commands.GetHistory();
            const uint32_t limit = GetCount(arguments, "limit", kDefaultHistoryLimit);
            festd::vector<TransactionInfo> transactions;
            history.VisitTransactions([&transactions](const TransactionInfo& info) {
                transactions.push_back(info);
                return true;
            });

            const uint32_t first = transactions.size() > limit ? transactions.size() - limit : 0;
            JsonOutput output;
            JsonWriter& writer = output.m_writer;
            writer.StartObject();
            WriteKey(writer, "canUndo");
            writer.Bool(history.CanUndo());
            WriteKey(writer, "canRedo");
            writer.Bool(history.CanRedo());
            WriteKey(writer, "hasUnsavedChanges");
            writer.Bool(history.IsDirty());
            WriteKey(writer, "steps");
            writer.StartArray();
            for (uint32_t index = first; index < transactions.size(); ++index)
            {
                const TransactionInfo& info = transactions[index];
                const festd::ascii_view source = GetSourceName(info.m_source);
                writer.StartObject();
                WriteKey(writer, "id");
                writer.Uint(info.m_id);
                WriteKey(writer, "label");
                WriteString(writer, info.m_label.IsValid() ? festd::string_view{ festd::ascii_view{ info.m_label } } : "");
                WriteKey(writer, "source");
                writer.String(source.data(), static_cast<rapidjson::SizeType>(source.size()));
                WriteKey(writer, "undone");
                writer.Bool(info.m_isUndone);
                writer.EndObject();
            }

            writer.EndArray();
            writer.EndObject();
            Send(MakeToolResult(requestID, output.Take(), false));
            return;
        }

        Send(MakeToolResult(requestID, Fmt::Format("Unknown tool '{}'", tool), true));
    }


    void McpServer::CompleteScript(const uint64_t call, lua_State* thread, const ScriptState state,
                                   const festd::string_view error, const festd::string_view output, const bool isWorldQuery)
    {
        festd::string requestID;
        for (uint32_t index = 0; index < m_calls.size(); ++index)
        {
            if (m_calls[index].m_call != call)
                continue;

            requestID = std::move(m_calls[index].m_requestID);
            m_replyConnection = m_calls[index].m_connection;
            m_calls.erase(m_calls.begin() + index);
            break;
        }

        if (requestID.empty())
            return;

        const bool isFinished = state == ScriptState::kFinished;
        JsonOutput text;
        JsonWriter& writer = text.m_writer;
        if (isWorldQuery && isFinished && thread != nullptr && lua_gettop(thread) > 0)
        {
            // An empty table is a list of no entities, not an object.
            if (lua_objlen(thread, 1) == 0)
            {
                writer.StartArray();
                writer.EndArray();
            }
            else
            {
                WriteLua(writer, thread, 1, 0);
            }

            Send(MakeToolResult(requestID, text.Take(), false));
            return;
        }

        writer.StartObject();
        if (isFinished && thread != nullptr)
        {
            WriteKey(writer, "results");
            writer.StartArray();
            for (int32_t index = 1; index <= lua_gettop(thread); ++index)
                WriteLua(writer, thread, index, 0);

            writer.EndArray();
        }

        if (!output.empty())
        {
            WriteKey(writer, "output");
            WriteString(writer, output);
        }

        if (!isFinished)
        {
            WriteKey(writer, "error");
            WriteString(writer, error);
        }

        writer.EndObject();
        Send(MakeToolResult(requestID, text.Take(), !isFinished));
    }


    void McpServer::Send(festd::string&& message)
    {
        {
            std::lock_guard lock{ m_lock };
            if (m_replyConnection != m_connection.load())
                return;

            m_outgoing.push_back(std::move(message));
        }

        if (m_transport && m_transport->m_outgoingEvent)
            SetEvent(m_transport->m_outgoingEvent);
    }


    void McpServer::FinishScreenshot()
    {
        festd::vector<std::byte> png;
        festd::string error;
        const AsyncStatus status = m_desc.m_host->PollScreenshot(png, error);
        if (status == AsyncStatus::kPending)
            return;

        const festd::string requestID = std::move(m_screenshotCall);
        m_screenshotCall.clear();
        m_replyConnection = m_screenshotConnection;
        if (status == AsyncStatus::kFailed)
        {
            Send(MakeToolResult(requestID, error, true));
            return;
        }

        festd::string data;
        AppendBase64(png, data);

        JsonOutput output;
        JsonWriter& writer = output.m_writer;
        WriteResponseStart(writer, requestID);
        writer.StartObject();
        WriteKey(writer, "content");
        writer.StartArray();
        writer.StartObject();
        WriteKey(writer, "type");
        writer.String("image");
        WriteKey(writer, "data");
        WriteString(writer, data);
        WriteKey(writer, "mimeType");
        writer.String("image/png");
        writer.EndObject();
        writer.EndArray();
        writer.EndObject();
        writer.EndObject();
        Send(output.Take());
    }


    void McpServer::RemoveInstanceFile()
    {
        if (m_instanceFile.empty())
            return;

        IO::File::Delete(m_instanceFile);
        m_instanceFile = {};
    }
} // namespace FE::Commands
