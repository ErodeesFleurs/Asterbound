#include <cstdio>
extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
}
import std;
import star.lua;
import star.directives;
import star.performance;
import star.json;
import star.string;
import star.string_view;
import star.list;
import star.map;
import star.set;
import star.optional;
import star.format;
import star.text_formatter;
import star.output_proxy;
import star.array;
import star.thread;
import star.time;

import star.ref_ptr;
import star.memory;
import star.lexical_cast;
import star.byte_array;
import star.math_common;
import star.algorithm;
namespace Star {

namespace {
using lua_detail::LuaStackRestore;

// Consume one intermediate key, leaving the last key (possibly empty) in path.
std::optional<std::string_view> take_path_prefix(std::string_view& path) {
    auto dot = path.find('.');
    if (dot == std::string_view::npos)
        return std::nullopt;
    auto key = path.substr(0, dot);
    path.remove_prefix(dot + 1);
    return key;
}

std::expected<void, StarException> validate_native_lua_value(lua_State& state, int index) {
    int type = lua_type(&state, index);
    if (type == LUA_TLIGHTUSERDATA)
        return std::unexpected(LuaException("Unsupported type in popLuaValue"));
    if (type == LUA_TUSERDATA) {
        // Only the metatable probe pushes a value. Scalar conversion is read-only.
        if (!lua_checkstack(&state, 1))
            return std::unexpected(LuaException("Exhausted the Lua stack while reading a value"));
        if (!lua_getmetatable(&state, index))
            return std::unexpected(LuaException("Userdata in popLuaValue missing metatable"));
        lua_pop(&state, 1);
    }
    return {};
}

std::optional<LuaInt> exact_float_as_integer(LuaFloat value) {
    if (!std::isfinite(value) || value < LuaFloat(std::numeric_limits<LuaInt>::min()) ||
        value >= -LuaFloat(std::numeric_limits<LuaInt>::min()))
        return {};
    auto integer = static_cast<LuaInt>(value);
    if (static_cast<LuaFloat>(integer) == value)
        return integer;
    return {};
}

std::optional<LuaInt> stack_as_integer(LuaStackValue const& value) {
    if (value.is<LuaInt>())
        return value.as<LuaInt>();
    if (value.is<LuaFloat>())
        return exact_float_as_integer(value.as<LuaFloat>());
    return {};
}

int json_new_index(lua_State* state) {
    if (!lua_getmetatable(state, 1))
        return luaL_error(state, "JSON table missing metatable");
    lua_getfield(state, -1, "__nils");
    if (!lua_istable(state, -1))
        return luaL_error(state, "JSON table missing null tracking table");
    lua_pushvalue(state, 2);
    if (lua_isnil(state, 3))
        lua_pushinteger(state, 0);
    else
        lua_pushnil(state);
    lua_rawset(state, -3);
    lua_settop(state, 3);
    lua_rawset(state, 1);
    return 0;
}

// Leave the null tracker above the table. Every exported container owns both
// its metatable and tracker: Lua code may mutate either one independently.
void install_json_metadata(lua_State& state, int table, LuaInt hint) {
    lua_createtable(&state, 0, 3);
    lua_newtable(&state);
    lua_pushvalue(&state, -1);
    lua_setfield(&state, -3, "__nils");
    lua_pushcfunction(&state, json_new_index);
    lua_setfield(&state, -3, "__newindex");
    lua_pushinteger(&state, hint);
    lua_setfield(&state, -3, "__typehint");
    lua_pushvalue(&state, -2);
    lua_setmetatable(&state, table);
    lua_remove(&state, -2);
}

// One protected call for the whole tree. Only trivial locals may span a Lua
// allocation here: an allocation error can longjmp back to the outer call.
void push_json_value(lua_State& state, Json const& value);

template <json_container Container>
void push_json_table(lua_State& state, Container const& values) {
    static_assert(std::is_trivially_destructible_v<decltype(values.begin())>);
    if (values.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
        luaL_error(&state, "Too many entries for a Lua JSON container");
    luaL_checkstack(&state, 6, "building a JSON table");
    constexpr bool ARRAY = std::same_as<Container, JsonArray>;
    auto size = static_cast<int>(values.size());
    lua_createtable(&state, ARRAY ? size : 0, ARRAY ? 0 : size);
    int table = lua_gettop(&state);
    install_json_metadata(state, table, ARRAY ? 1 : 2);
    int nils = table + 1;
    if constexpr (ARRAY) {
        LuaInt index = 0;
        for (auto const& child : values) {
            if (child.is_null()) {
                lua_pushinteger(&state, 0);
                lua_rawseti(&state, nils, ++index);
            } else {
                push_json_value(state, child);
                lua_rawseti(&state, table, ++index);
            }
        }
    } else {
        for (auto const& [key, child] : values) {
            lua_pushlstring(&state, key.utf8().data(), key.utf8().size());
            if (child.is_null()) {
                lua_pushinteger(&state, 0);
                lua_rawset(&state, nils);
            } else {
                push_json_value(state, child);
                lua_rawset(&state, table);
            }
        }
    }
    lua_pop(&state, 1);
}

void push_json_value(lua_State& state, Json const& value) {
    switch (value.type()) {
        case Json::Type::Null:
            lua_pushnil(&state);
            return;
        case Json::Type::Bool:
            lua_pushboolean(&state, *value.as<bool>());
            return;
        case Json::Type::Int:
            lua_pushinteger(&state, *value.as<std::int64_t>());
            return;
        case Json::Type::Float:
            lua_pushnumber(&state, *value.as<double>());
            return;
        case Json::Type::String:
            {
                auto const& bytes = value.string_ref()->get().utf8();
                lua_pushlstring(&state, bytes.data(), bytes.size());
                return;
            }
        case Json::Type::Array:
            {
                auto const& array = value.array_ref()->get();
                return push_json_table(state, array);
            }
        case Json::Type::Object:
            {
                auto const& object = value.object_ref()->get();
                return push_json_table(state, object);
            }
    }
    std::unreachable();
}

template <json_container Container>
std::expected<void, StarException> push_json_container(LuaStack stack, Container const& values) {
    auto input = std::cref(values);
    lua_pushlightuserdata(&stack.state(), &input);
    return stack.call(
        +[](lua_State* state) {
            auto const& container = *static_cast<decltype(input) const*>(lua_touserdata(state, 1));
            push_json_table(*state, container.get());
            return 1;
        },
        1, 1);
}
}  // namespace

std::expected<void, StarException> LuaStackValue::set_json_metatable(Json::Type type) const {
    if (!is<LuaTable>() || (type != Json::Type::Array && type != Json::Type::Object))
        return std::unexpected(LuaException("JSON metadata requires a table and a container type"));
    LuaStackRestore restore(stack_.state());
    if (auto pushed = stack_.push(*this); !pushed)
        return pushed;
    if (auto pushed = stack_.push(type == Json::Type::Array ? 1 : 2); !pushed)
        return pushed;
    return stack_.call(
        +[](lua_State* state) {
            install_json_metadata(*state, 1, lua_tointeger(state, 2));
            return 0;
        },
        2, 0);
}

// Keep the guard in the closure's own userdata, not in a second heap-allocated
// std::function. Saving one Lua function must not retain the rest of its group.
struct LuaEngine::WrappedFunction {
    lua_detail::LuaWrappedFunction function;
    std::stop_token lifetime;

    std::expected<int, StarException> operator()(LuaStack stack) const {
        if (lifetime.stop_requested())
            return std::unexpected(LuaException("Lua callback scope is retired"));
        auto& engine = stack.engine();
        if (lifetime == std::stop_token{} || engine.promise_lifetime() == lifetime)
            return function(stack);
        auto previous = engine.set_promise_lifetime(lifetime);
        auto restore = make_scope_exit([&] { engine.set_promise_lifetime(std::move(previous)); });
        return function(stack);
    }

    static int invoke(lua_State* state);

    // The metatable is already rooted on this stack. Attach __gc before
    // allocating the closure so a failed allocation still releases the capture.
    static void push(lua_State& state, int metatable, lua_detail::LuaWrappedFunction& function,
                     std::stop_token const& lifetime) {
        new (lua_newuserdatauv(&state, sizeof(WrappedFunction), 0))
            WrappedFunction{std::move(function), lifetime};
        lua_pushvalue(&state, metatable);
        lua_setmetatable(&state, -2);
        lua_pushcclosure(&state, invoke, 1);
    }
};

std::expected<void, StarException> LuaStack::push_callback_table(LuaCallbacks const& callbacks,
                                                                 std::stop_token lifetime) const {
    return engine_.push_callbacks_(state_, callbacks, std::move(lifetime));
}

std::expected<void, StarException>
LuaEngine::push_callbacks_(lua_State& state, LuaCallbacks const& callbacks, std::stop_token lifetime,
                           std::optional<CallbackDestination> destination) {
    LuaStackRestore restore(state);
    auto const& entries = callbacks.callbacks();
    if (entries.size() > static_cast<size_t>(std::numeric_limits<int>::max()))
        return std::unexpected(LuaException("Too many callbacks for a Lua table"));
    if (!lua_checkstack(&state, 4))
        return std::unexpected(LuaException("Exhausted the Lua stack while installing callbacks"));

    // Both a global lookup and a GC finalizer can reenter the host and replace
    // the source group. Own one copy per target, outside the longjmp boundary.
    struct Input {
        std::vector<std::pair<String, lua_detail::LuaWrappedFunction>> functions;
        std::stop_token lifetime;
        std::optional<CallbackDestination> destination;
    } input{{}, lifetime.stop_possible() ? std::move(lifetime) : std::stop_token{},
            std::move(destination)};
    input.functions.reserve(entries.size());
    for (auto const& [name, function] : entries)
        input.functions.emplace_back(name, function);

    lua_pushlightuserdata(&state, &input);
    if (input.destination)
        push_handle_(state, input.destination->context);
    LuaStack stack(*this, state);
    auto installed = stack.call(
        [](lua_State* state) {
            auto& input = *static_cast<Input*>(lua_touserdata(state, 1));
            if (input.destination) {
                auto const& key = input.destination->name.utf8();
                lua_pushlstring(state, key.data(), key.size());
                lua_pushvalue(state, -1);
                if (lua_gettable(state, 2) != LUA_TNIL)
                    return 1;
                lua_pop(state, 1);
            }

            lua_createtable(state, 0, static_cast<int>(input.functions.size()));
            int table = lua_gettop(state);
            lua_rawgeti(state, LUA_REGISTRYINDEX,
                        lua_engine_(*state).wrappedFunctionMetatableRegistryId_);
            int metatable = lua_gettop(state);
            for (std::size_t i = 0; i < input.functions.size(); ++i) {
                auto& [name, function] = input.functions[i];
                auto const& key = name.utf8();
                lua_pushlstring(state, key.data(), key.size());
                WrappedFunction::push(*state, metatable, function, input.lifetime);
                lua_rawset(state, table);
            }
            lua_pop(state, 1);
            if (!input.destination)
                return 1;
            lua_settable(state, 2);
            return 0;
        },
        input.destination ? 2 : 1, 1);
    if (!installed)
        return installed;
    if (input.destination)
        return stack.value(-1).validate();
    ++restore.top;
    return {};
}

std::expected<void, StarException> LuaStack::call(lua_CFunction function, int nargs,
                                                  int nresults) const {
    if (!lua_checkstack(&state_, nresults == LUA_MULTRET ? 2 : std::max(2, nresults + 1)))
        return std::unexpected(
            LuaException("Exhausted the Lua stack while entering a protected call"));
    lua_pushcfunction(&state_, function);
    lua_insert(&state_, -nargs - 1);
    return engine_.handle_error_(state_, engine_.pcall_with_traceback_(state_, nargs, nresults));
}

std::expected<void, StarException> LuaStack::load(LuaStackValue environment,
                                                  std::span<char const> contents,
                                                  String const& name) const {
    if (&environment.stack().engine() != &engine_)
        return std::unexpected(LuaException("Lua environments cannot be shared between engines"));
    if (&environment.stack().state() != &state_)
        return std::unexpected(LuaException("Lua environments must belong to the loading stack"));
    if (!environment.is<LuaTable>())
        return std::unexpected(LuaConversionException("Lua script environment must be a table"));
    auto invocation = engine_.enter_host_();
    LuaStackRestore restore(state_);
    if (!lua_checkstack(&state_, 2))
        return std::unexpected(LuaException("Exhausted the Lua stack while loading a script"));
    auto loaded =
        engine_.handle_source_error_(state_,
                                     luaL_loadbuffer(&state_, contents.data(), contents.size(),
                                                     name.empty() ? nullptr : name.utf8().c_str()),
                                     name);
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));
    lua_pushvalue(&state_, environment.index());
    lua_setupvalue(&state_, -2, 1);
    auto entered = engine_.increment_recursion_level_();
    if (!entered)
        return std::unexpected(std::move(entered.error()));
    performance::Span call(performance::Metric::LuaCall);
    int res = engine_.pcall_with_traceback_(state_, 0, 0);
    engine_.decrement_recursion_level_();
    return engine_.handle_error_(state_, res);
}

std::expected<void, StarException> LuaStack::push_string(std::string_view value) const {
    if (!lua_checkstack(&state_, 2))
        return std::unexpected(LuaException("Exhausted the Lua stack while pushing a string"));
    lua_pushlightuserdata(&state_, &value);
    return call(
        +[](lua_State* state) {
            auto& value = *static_cast<std::string_view*>(lua_touserdata(state, 1));
            lua_pushlstring(state, value.data(), value.size());
            return 1;
        },
        1, 1);
}

std::expected<LuaStackValue, StarException> LuaStack::create_table(int narr, int nrec) const {
    if (!lua_checkstack(&state_, 2))
        return std::unexpected(LuaException("Exhausted the Lua stack while creating a table"));
    int sizes[] = {narr, nrec};
    lua_pushlightuserdata(&state_, sizes);
    auto created = call(
        +[](lua_State* state) {
            auto sizes = static_cast<int*>(lua_touserdata(state, 1));
            lua_createtable(state, sizes[0], sizes[1]);
            return 1;
        },
        1, 1);
    if (!created)
        return std::unexpected(std::move(created.error()));
    return value(-1);
}

StringView LuaStackValue::string_view() const {
    std::size_t size;
    auto data = lua_tolstring(&stack_.state(), index_, &size);
    return StringView(std::string_view(data, size));
}

std::expected<void, StarException> LuaStackValue::validate() const {
    return validate_native_lua_value(stack_.state(), index_);
}

std::expected<LuaValue, StarException> LuaStackValue::own() const {
    auto& state = stack_.state();
    auto type = lua_type(&state, index_);
    switch (type) {
        case LUA_TNONE:
        case LUA_TNIL:
            return LuaNilType{};
        case LUA_TBOOLEAN:
            return as<LuaBoolean>();
        case LUA_TNUMBER:
            if (lua_isinteger(&state, index_))
                return as<LuaInt>();
            return as<LuaFloat>();
        case LUA_TUSERDATA:
            if (auto valid = validate(); !valid)
                return std::unexpected(std::move(valid.error()));
            break;
        case LUA_TSTRING:
        case LUA_TTABLE:
        case LUA_TFUNCTION:
        case LUA_TTHREAD:
            break;
        default:
            return std::unexpected(LuaException("Unsupported type in popLuaValue"));
    }

    if (!lua_checkstack(&state, 1))
        return std::unexpected(LuaException("Exhausted the Lua stack while reading a value"));
    lua_pushvalue(&state, index_);
    auto handle = stack_.engine().pop_handle_(state);
    if (!handle)
        return std::unexpected(std::move(handle.error()));
    lua_detail::LuaHandle reference(LuaEnginePtr(stack_.engine()), *handle);
    switch (type) {
        case LUA_TSTRING:
            return LuaString(std::move(reference));
        case LUA_TTABLE:
            return LuaTable(std::move(reference));
        case LUA_TFUNCTION:
            return LuaFunction(std::move(reference));
        case LUA_TTHREAD:
            return LuaThread(std::move(reference));
        case LUA_TUSERDATA:
            return LuaUserData(std::move(reference));
        default:
            std::unreachable();
    }
}

std::expected<LuaInt, StarException> LuaStackValue::raw_length() const {
    return static_cast<LuaInt>(lua_rawlen(&stack_.state(), index_));
}

std::expected<LuaInt, StarException> LuaStackValue::length() const {
    auto& state = stack_.state();
    LuaStackRestore restore(state);
    if (!lua_checkstack(&state, 2))
        return std::unexpected(LuaException("Exhausted the Lua stack while measuring a table"));
    lua_pushvalue(&state, index_);
    auto measured = stack_.call(
        +[](lua_State* state) {
            lua_len(state, 1);
            return 1;
        },
        1, 1);
    if (!measured)
        return std::unexpected(std::move(measured.error()));
    return static_cast<LuaInt>(lua_tointeger(&state, -1));
}

namespace {
using LuaDiagnosticResult = std::expected<void, StarException>;
using LuaDiagnosticValue = std::variant<LuaNilType, LuaBoolean, LuaInt, LuaFloat, std::string_view,
                                        LuaStackValue, LuaValue>;

std::expected<LuaDiagnosticValue, StarException> prepare_lua_diagnostic_value(LuaStackValue value) {
    switch (lua_type(&value.stack().state(), value.index())) {
        case LUA_TNIL:
            return LuaNilType{};
        case LUA_TBOOLEAN:
            return value.as<LuaBoolean>();
        case LUA_TNUMBER:
            if (value.is<LuaInt>())
                return value.as<LuaInt>();
            return value.as<LuaFloat>();
        case LUA_TSTRING:
            return value.string_view().utf8();
        case LUA_TTABLE:
            return value;
        default:
            // Opaque values need an actual registry reference for their label.
            return value.own().transform(
                [](LuaValue&& owned) { return LuaDiagnosticValue(std::move(owned)); });
    }
}

struct LuaDiagnosticWriter {
    TextBuffer& output;

    template <typename Value>
    LuaDiagnosticResult operator()(Value const& value) const {
        if constexpr (std::same_as<Value, LuaTable> || std::same_as<Value, LuaStackValue>) {
            return write_table_(value);
        } else if constexpr (std::same_as<Value, LuaDiagnosticValue> ||
                             std::same_as<Value, LuaValue>) {
            return std::visit(*this, value);
        } else if constexpr (std::same_as<Value, LuaNilType>) {
            output.append("nil");
        } else if constexpr (std::same_as<Value, LuaBoolean>) {
            output.append(value ? "true" : "false");
        } else if constexpr (std::same_as<Value, LuaInt> || std::same_as<Value, LuaFloat>) {
            append_text(output, value);
        } else if constexpr (std::same_as<Value, LuaString>) {
            return (*this)(value.view().utf8());
        } else if constexpr (std::same_as<Value, std::string_view>) {
            output.append(value.substr(0, value.find('\0')));
        } else {
            if constexpr (std::same_as<Value, LuaFunction>) {
                output.append("<function reg:");
            } else if constexpr (std::same_as<Value, LuaThread>) {
                output.append("<thread reg:");
            } else {
                static_assert(std::same_as<Value, LuaUserData>);
                output.append("<userdata reg:");
            }
            append_text(output, value.handle_index());
            output.push_back('>');
        }
        return {};
    }
private:
    template <typename Table>
    LuaDiagnosticResult write_table_(Table const& table) const {
        output.push_back('{');
        bool first = true;
        auto result =
            table.iterate([&](LuaStackValue key, LuaStackValue value) -> LuaDiagnosticResult {
                // The iterator validates both slots. Prepare both before committing
                // entry text so failure to acquire an opaque reference is atomic too.
                auto preparedKey = prepare_lua_diagnostic_value(key);
                if (!preparedKey)
                    return std::unexpected(std::move(preparedKey.error()));
                auto preparedValue = prepare_lua_diagnostic_value(value);
                if (!preparedValue)
                    return std::unexpected(std::move(preparedValue.error()));
                if (!std::exchange(first, false))
                    output.append(", ");
                if (auto written = (*this)(*preparedKey); !written)
                    return written;
                output.append(": ");
                return (*this)(*preparedValue);
            });
        if (!result)
            return result;
        output.push_back('}');
        return {};
    }
};
}  // namespace

std::expected<void, StarException> write_text(TextBuffer& output, LuaValue const& value) {
    return LuaDiagnosticWriter{output}(value);
}

std::expected<String, StarException> print_lua_value(LuaValue const& value) {
    TextBuffer output;
    auto result = write_text(output, value);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return String(std::move(output).str());
}

std::expected<bool, StarException> LuaTable::contains(std::string_view key) const {
    return contains<std::string_view>(key);
}

std::expected<void, StarException> LuaTable::remove(std::string_view key) const {
    return set(key, LUA_NIL);
}

std::expected<LuaInt, StarException> LuaTable::length() const {
    auto& eng = engine();
    LuaStackRestore restore(*eng.state_);
    if (!lua_checkstack(eng.state_.get(), 1))
        return std::unexpected(LuaException("Exhausted the Lua stack while measuring a table"));
    eng.push_handle_(*eng.state_, handle_index());
    return LuaStack(eng, *eng.state_).value(-1).length();
}

std::expected<std::optional<LuaTable>, StarException> LuaTable::get_metatable() const {
    return engine().table_get_metatable_(handle_index());
}

std::expected<void, StarException> LuaTable::set_metatable(LuaTable const& table) const {
    return engine().table_set_metatable_(handle_index(), table);
}

std::expected<LuaInt, StarException> LuaTable::raw_length() const {
    auto& eng = engine();
    LuaStackRestore restore(*eng.state_);
    if (!lua_checkstack(eng.state_.get(), 1))
        return std::unexpected(LuaException("Exhausted the Lua stack while measuring a table"));
    eng.push_handle_(*eng.state_, handle_index());
    return LuaStack(eng, *eng.state_).value(-1).raw_length();
}

std::expected<void, StarException> LuaCallbacks::copy_callback(String srcName, String dstName) {
    auto callback = callbacks_.get(srcName);
    if (!callback)
        return std::unexpected(std::move(callback.error()));
    callbacks_.set(dstName, callback->get());
    return {};
}

std::expected<void, StarException>
LuaCallbacks::track_image_call_(StringMap<lua_detail::LuaWrappedFunction>& callbacks,
                                String const& name) {
    auto callback = callbacks.get(name);
    if (!callback)
        return std::unexpected(std::move(callback.error()));
    auto& wrapped = callback->get();
    wrapped = [api = name, invoke = std::move(wrapped)](LuaStack stack) {
        ImageScriptScope script(stack.engine().image_source_(stack.state(), api));
        return invoke(stack);
    };
    return {};
}

bool LuaCallbacks::remove_callback(String name) {
    return callbacks_.remove(name);
}

std::expected<void, StarException> LuaCallbacks::merge(LuaCallbacks const& callbacks) {
    for (auto const& pair : callbacks.callbacks_) {
        auto added = callbacks_.add(pair.first, pair.second);
        if (!added)
            return std::unexpected(LuaException(
                Star::format("Failed to merge LuaCallbacks: {}",
                             Star::output_exception(ExceptionDiagnostic(added.error()), true))));
    }
    return {};
}

StringMap<lua_detail::LuaWrappedFunction> const& LuaCallbacks::callbacks() const {
    return callbacks_;
}

std::expected<bool, StarException> LuaContext::contains_path(std::string_view path) const {
    auto& eng = engine();
    LuaStackRestore restore(*eng.state_);
    if (auto pushed = eng.push_context_path_(handle_index(), path); !pushed)
        return std::unexpected(std::move(pushed.error()));
    auto value = LuaStack(eng, *eng.state_).value(-1);
    if (auto valid = value.validate(); !valid)
        return std::unexpected(std::move(valid.error()));
    return !value.is<LuaNilType>();
}

std::expected<void, StarException> LuaContext::load(std::span<char const> contents,
                                                    String const& name) {
    auto& eng = engine();
    LuaStackRestore restore(*eng.state_);
    if (!lua_checkstack(eng.state_.get(), 1))
        return std::unexpected(LuaException("Exhausted the Lua stack while loading a context"));
    eng.push_handle_(*eng.state_, handle_index());
    LuaStack stack(eng, *eng.state_);
    return stack.load(stack.value(-1), contents, name);
}

std::expected<void, StarException> LuaContext::load(String const& contents, String const& name) {
    return load(std::span(contents.utf8()), name);
}

std::expected<void, StarException> LuaContext::load(ByteArray const& contents, String const& name) {
    return load(contents.span(), name);
}

std::expected<void, StarException>
LuaContext::set_require_function(RequireFunction requireFunction) {
    return engine().set_context_require_(handle_index(), std::move(requireFunction));
}

std::expected<void, StarException> LuaContext::set_callbacks(String const& tableName,
                                                             LuaCallbacks const& callbacks,
                                                             std::stop_token lifetime) const {
    auto& eng = engine();
    auto invocation = eng.enter_host_();
    return eng.push_callbacks_(*eng.state_, callbacks, std::move(lifetime),
                               LuaEngine::CallbackDestination{handle_index(), tableName});
}

std::expected<LuaString, StarException> LuaContext::create_string(String const& str) {
    return engine().create_string(str);
}

std::expected<LuaString, StarException> LuaContext::create_string(std::string_view str) {
    return engine().create_string(str);
}

std::expected<LuaTable, StarException> LuaContext::create_table() {
    return engine().create_table();
}

std::expected<void, StarException> LuaConverter<Json>::from(LuaStack stack, Json const& v) {
    // Keep the immutable owner outside the protected call, even if a hook
    // replaces the source during export. Scalars need no allocating Lua API.
    auto type = v.type();
    if (type == Json::Type::Array || type == Json::Type::Object || type == Json::Type::String) {
        Json const root = v;
        if (type == Json::Type::Array)
            return push_json_container(stack, root.array_ref()->get());
        if (type == Json::Type::Object)
            return push_json_container(stack, root.object_ref()->get());
        return stack.push_string(root.string_ref()->get().utf8());
    }
    push_json_value(stack.state(), v);
    return {};
}

template <typename T>
std::expected<std::optional<T>, StarException> LuaEngine::stack_to_json_(LuaStackValue value) {
    auto& state = value.stack().state();
    auto index = value.index();
    if constexpr (std::same_as<T, Json>) {
        switch (lua_type(&state, index)) {
            case LUA_TNONE:
            case LUA_TNIL:
                return Json();
            case LUA_TBOOLEAN:
                return Json(lua_toboolean(&state, index) != 0);
            case LUA_TNUMBER:
                if (lua_isinteger(&state, index))
                    return Json(lua_tointeger(&state, index));
                return Json(lua_tonumber(&state, index));
            case LUA_TSTRING:
                return Json(value.to_string());
            case LUA_TTABLE:
                break;
            default:
                return std::nullopt;
        }
    } else {
        if (auto valid = value.validate(); !valid)
            return std::unexpected(std::move(valid.error()));
        if (!value.is<LuaTable>())
            return std::nullopt;
    }

    auto table = read_json_table_(state, index);
    if (!table)
        return std::unexpected(std::move(table.error()));
    // Nested values still become Json; only the requested top-level container
    // can be delivered without wrapping it in a shared Json value.
    using Result = std::expected<std::optional<T>, StarException>;
    return std::visit(
        []<typename Container>(Container&& container) -> Result {
            if constexpr (std::same_as<Container, std::monostate>)
                return std::nullopt;
            else if constexpr (std::same_as<T, Json> || std::same_as<T, Container>)
                return Result(std::in_place, std::in_place, std::move(container));
            else if (container.empty())
                return Result(std::in_place, std::in_place);
            else
                return std::nullopt;
        },
        std::move(*table));
}

std::expected<std::optional<Json>, StarException> LuaConverter<Json>::to(LuaStackValue v) {
    return v.stack().engine().stack_to_json_<Json>(v);
}

std::expected<void, StarException> LuaConverter<JsonObject>::from(LuaStack stack,
                                                                  JsonObject const& v) {
    return push_json_container(stack, v);
}

std::expected<std::optional<JsonObject>, StarException>
LuaConverter<JsonObject>::to(LuaStackValue v) {
    return v.stack().engine().stack_to_json_<JsonObject>(v);
}

std::expected<void, StarException> LuaConverter<JsonArray>::from(LuaStack stack,
                                                                 JsonArray const& v) {
    return push_json_container(stack, v);
}

std::expected<std::optional<JsonArray>, StarException>
LuaConverter<JsonArray>::to(LuaStackValue v) {
    return v.stack().engine().stack_to_json_<JsonArray>(v);
}

std::expected<LuaEnginePtr, StarException> LuaEngine::create(bool safe) {
    auto self = make_ref<LuaEngine>(ConstructionKey{});

    lua_Alloc allocator = reallocate_lua_storage;
    if (performance::ENABLED) {
        // Never record events inside Lua's allocator. Batch successful growth
        // until the outer host operation returns, including nested callbacks.
        allocator = [](void* data, void* ptr, std::size_t oldSize, std::size_t newSize) noexcept {
            // Lua may pass a type tag in oldSize for a fresh allocation.
            auto previous = ptr ? oldSize : 0;
            auto result = reallocate_lua_storage(data, ptr, oldSize, newSize);
            if (result && newSize > previous) {
                auto& engine = *static_cast<LuaEngine*>(data);
                ++engine.allocationCount_;
                engine.growthBytes_ += static_cast<std::int64_t>(newSize - previous);
            }
            return result;
        };
    }
    self->state_.reset(lua_newstate(allocator,
                                    performance::ENABLED ? std::addressof(*self) : nullptr,
                                    luaL_makeseed(nullptr)));

    self->scriptDefaultEnvRegistryId_ = LUA_NOREF;
    self->wrappedFunctionMetatableRegistryId_ = LUA_NOREF;
    self->requireFunctionMetatableRegistryId_ = LUA_NOREF;

    self->instructionLimit_ = 0;
    self->profilingEnabled_ = false;
    self->instructionMeasureInterval_ = 1000;
    self->instructionCount_ = 0;
    self->recursionLevel_ = 0;
    self->recursionLimit_ = 0;

    if (!self->state_)
        return std::unexpected(LuaException("Failed to initialize Lua"));

    lua_checkstack(self->state_.get(), 5);
    using EngineBorrow = std::reference_wrapper<LuaEngine>;
    static_assert(sizeof(EngineBorrow) <= LUA_EXTRASPACE);
    std::construct_at(static_cast<EngineBorrow*>(lua_getextraspace(self->state_.get())), *self);
    lua_setwarnf(
        self->state_.get(),
        [](void* userdata, char const* message, int continued) {
            auto& self = *static_cast<LuaEngine*>(userdata);
            self.warningMessage_ += message;
            if (!continued) {
                if (auto written = Star::print(*stderr, "Lua warning: {}\n", self.warningMessage_);
                    !written)
                    std::_Exit(1);
                self.warningMessage_.clear();
            }
        },
        std::addressof(*self));
    auto initialize = [](lua_State* state) {
        auto& self = lua_engine_(*state);
        bool safe = lua_toboolean(state, 1);
        lua_settop(state, 0);
        lua_createtable(state, 64, 0);
        self.diagnosticStringsRegistryId_ = luaL_ref(state, LUA_REGISTRYINDEX);

        // Create the common message handler function for pcall to print a better
        // message with a traceback
        lua_pushcfunction(state, [](lua_State* state) {
            auto& self = lua_engine_(*state);
            if (lua_type(state, 1) == LUA_TNUMBER) {
                // Match traceback's numeric coercion before owning host metadata.
                lua_pushcfunction(state, [](lua_State* state) {
                    lua_tolstring(state, 1, nullptr);
                    return 1;
                });
                lua_pushvalue(state, 1);
                if (lua_pcall(state, 1, 1, 0) != LUA_OK)
                    return lua_error(state);
                lua_replace(state, 1);
            }
            {
                auto entry = self.find_diagnostic_entry_(*state, 1);
                auto nonRecoverableError = entry ? entry->get().nonRecoverableError : std::nullopt;
                auto summary = std::make_shared<ExceptionSummary const>(
                    self.capture_diagnostic_(*state, *state, 1,
                                             ExceptionSummaryKind::ScriptRuntime));
                self.remember_diagnostic_(*state, 1, std::move(summary),
                                          std::move(nonRecoverableError));
            }
            // Keep limit sentinels untouched, including their native error types.
            if (lua_islightuserdata(state, 1)) {
                void* error = lua_touserdata(state, 1);
                if (error == &gLuaInstructionLimitExceptionKey ||
                    error == &gLuaRecursionLimitExceptionKey)
                    return 1;
            }

            luaL_traceback(state, state, lua_tostring(state, 1), 0);
            {
                if (auto entry = self.find_diagnostic_entry_(*state, 1)) {
                    auto summary = entry->get().summary;
                    auto nonRecoverableError = entry->get().nonRecoverableError;
                    if (summary)
                        self.append_source_diagnostics_(*state, *state, *summary);
                    self.remember_diagnostic_(*state, -1, std::move(summary),
                                              std::move(nonRecoverableError));
                }
            }
            lua_remove(state, 1);
            return 1;
        });
        self.pcallTracebackMessageHandlerRegistryId_ = luaL_ref(state, LUA_REGISTRYINDEX);

        // Create the common metatable for wrapped functions
        lua_newtable(state);
        lua_pushcfunction(state, [](lua_State* state) {
            std::destroy_at(static_cast<WrappedFunction*>(lua_touserdata(state, 1)));
            return 0;
        });
        lua_detail::raw_set_field(*state, -2, "__gc");
        lua_pushboolean(state, 0);
        lua_detail::raw_set_field(*state, -2, "__metatable");
        self.wrappedFunctionMetatableRegistryId_ = luaL_ref(state, LUA_REGISTRYINDEX);

        // Create the common metatable for require functions
        lua_newtable(state);
        lua_pushcfunction(state, [](lua_State* state) {
            auto& func = *static_cast<LuaContext::RequireFunction*>(lua_touserdata(state, 1));
            std::destroy_at(&func);
            return 0;
        });
        lua_detail::raw_set_field(*state, -2, "__gc");
        lua_pushboolean(state, 0);
        lua_detail::raw_set_field(*state, -2, "__metatable");
        self.requireFunctionMetatableRegistryId_ = luaL_ref(state, LUA_REGISTRYINDEX);

        // Load all base libraries and prune them of unsafe functions

        luaL_requiref(state, "_ENV", luaopen_base, true);
        if (safe) {
            StringSet baseWhitelist = {"assert",   "error",        "getmetatable", "ipairs",
                                       "next",     "pairs",        "pcall",        "print",
                                       "rawequal", "rawget",       "rawlen",       "rawset",
                                       "select",   "setmetatable", "tonumber",     "tostring",
                                       "type",     "unpack",       "_VERSION",     "xpcall"};

            lua_pushnil(state);
            while (lua_next(state, -2) != 0) {
                lua_pop(state, 1);
                String key(std::string_view(lua_tostring(state, -1)));

                if (!baseWhitelist.contains(key)) {
                    lua_pushvalue(state, -1);
                    lua_pushnil(state);
                    lua_rawset(state, -4);
                }
            }
        }
        lua_pop(state, 1);

        luaL_requiref(state, "os", luaopen_os, true);
        if (safe) {
            StringSet osWhitelist = {"clock", "difftime", "time", "date"};

            lua_pushnil(state);
            while (lua_next(state, -2) != 0) {
                lua_pop(state, 1);
                String key(std::string_view(lua_tostring(state, -1)));

                if (!osWhitelist.contains(key)) {
                    lua_pushvalue(state, -1);
                    lua_pushnil(state);
                    lua_rawset(state, -4);
                }
            }
        }
        lua_pop(state, 1);

        // loads a lua base library, leaves it at the top of the stack
        // Only terminated literal library names enter this native Lua adapter.
        auto loadBaseLibrary = [](lua_State& state, std::string_view modname, lua_CFunction openf) {
            luaL_requiref(&state, modname.data(), openf, true);

            // set __metatable metamethod to false
            // otherwise scripts can access and mutate the metatable, allowing passing values
            // between script contexts, breaking the sandbox
            lua_newtable(&state);
            lua_pushliteral(&state, "__metatable");
            lua_pushboolean(&state, 0);
            lua_rawset(&state, -3);
            lua_setmetatable(&state, -2);
        };

        loadBaseLibrary(*state, "coroutine", luaopen_coroutine);
        // replace coroutine resume with one that appends tracebacks
        lua_pushliteral(state, "resume");
        lua_pushcfunction(state, &LuaEngine::coresume_with_traceback_);
        lua_rawset(state, -3);

        loadBaseLibrary(*state, "math", luaopen_math);
        loadBaseLibrary(*state, "string", luaopen_string);
        loadBaseLibrary(*state, "table", luaopen_table);
        lua_getfield(state, -1, "unpack");
        lua_setglobal(state, "unpack");
        loadBaseLibrary(*state, "utf8", luaopen_utf8);
        lua_pop(state, 5);

        if (!safe) {
            loadBaseLibrary(*state, "io", luaopen_io);
            loadBaseLibrary(*state, "package", luaopen_package);
            loadBaseLibrary(*state, "debug", luaopen_debug);
            lua_pop(state, 3);
        }

        // Make a shallow copy of the default script environment and save it for
        // resetting the global state.
        lua_rawgeti(state, LUA_REGISTRYINDEX, LUA_RIDX_GLOBALS);
        lua_newtable(state);
        lua_detail::shallow_copy(*state, -2, -1);
        self.scriptDefaultEnvRegistryId_ = luaL_ref(state, LUA_REGISTRYINDEX);
        lua_pop(state, 1);
        // Use Lua's own freelist layout rather than a version-specific registry slot.
        lua_pushboolean(state, 0);
        int temporary = luaL_ref(state, LUA_REGISTRYINDEX);
        luaL_unref(state, LUA_REGISTRYINDEX, temporary);
        return 0;
    };
    lua_pushcfunction(self->state_.get(), initialize);
    lua_pushboolean(self->state_.get(), safe);
    auto initialized = self->handle_error_(*self->state_, lua_pcall(self->state_.get(), 1, 0, 0));
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    auto install = [&self](std::string_view name,
                           std::expected<LuaFunction, StarException> function)
        -> std::expected<void, StarException> {
        if (!function)
            return std::unexpected(std::move(function.error()));
        return self->set_global(name, std::move(*function));
    };

    auto jarray = install("jarray", self->create_function(&lua_detail::jarray));
    if (!jarray)
        return std::unexpected(std::move(jarray.error()));
    auto jobject = install("jobject", self->create_function(&lua_detail::jobject));
    if (!jobject)
        return std::unexpected(std::move(jobject.error()));
    auto jremove = install("jremove", self->create_function(&lua_detail::jcont_remove));
    if (!jremove)
        return std::unexpected(std::move(jremove.error()));
    auto jsize = install("jsize", self->create_function(&lua_detail::jcont_size));
    if (!jsize)
        return std::unexpected(std::move(jsize.error()));
    auto jresize = install("jresize", self->create_function(&lua_detail::jcont_resize));
    if (!jresize)
        return std::unexpected(std::move(jresize.error()));
    auto sharedTable = self->create_table();
    if (!sharedTable)
        return std::unexpected(std::move(sharedTable.error()));
    auto shared = self->set_global("shared", std::move(*sharedTable));
    if (!shared)
        return std::unexpected(std::move(shared.error()));
    return self;
}

void LuaEngine::flush_allocations_() {
    if (allocationCount_) {
        performance::counter(performance::Metric::LuaAllocations,
                             std::exchange(allocationCount_, 0));
        performance::counter(performance::Metric::LuaGrowthBytes, std::exchange(growthBytes_, 0));
    }
}

LuaEngine::~LuaEngine() {
    if (!state_)
        return;
    // If we've had a stack space leak, this will not be zero
    if constexpr (Star::DEBUG_ENABLED) {
        Star::star_assert_failed((lua_gettop(state_.get()) == 0));
    }
    // Lua may run host callbacks from __gc. Keep the main state observable until
    // lua_close returns (unique_ptr::reset clears its pointer before closing).
    auto invocation = enter_host_();
    lua_close(state_.get());
    (void)state_.release();
}

void LuaEngine::set_instruction_limit(std::uint64_t instructionLimit) {
    if (instructionLimit != instructionLimit_) {
        instructionLimit_ = instructionLimit;
        update_count_hook_();
    }
}

std::uint64_t LuaEngine::instruction_limit() const {
    return instructionLimit_;
}

void LuaEngine::set_profiling_enabled(bool profilingEnabled) {
    if (profilingEnabled != profilingEnabled_) {
        profilingEnabled_ = profilingEnabled;
        profileEntries_.clear();
        update_count_hook_();
    }
}

bool LuaEngine::profiling_enabled() const {
    return profilingEnabled_;
}

List<LuaProfileEntry> LuaEngine::get_profile() {
    List<LuaProfileEntry> profileEntries;
    for (auto const& p : profileEntries_) {
        profileEntries.push_back(*p.second);
    }

    return profileEntries;
}

void LuaEngine::set_instruction_measure_interval(unsigned measureInterval) {
    if (measureInterval != instructionMeasureInterval_) {
        instructionMeasureInterval_ = measureInterval;
        update_count_hook_();
    }
}

unsigned LuaEngine::instruction_measure_interval() const {
    return instructionMeasureInterval_;
}

void LuaEngine::set_recursion_limit(unsigned recursionLimit) {
    recursionLimit_ = recursionLimit;
}

unsigned LuaEngine::recursion_limit() const {
    return recursionLimit_;
}

std::expected<ByteArray, StarException> LuaEngine::compile(std::span<char const> contents,
                                                           String const& name) {
    LuaStackRestore stack(*state_);
    if (!lua_checkstack(state_.get(), 2))
        return std::unexpected(LuaException("Exhausted the Lua stack while compiling a script"));
    auto loaded =
        handle_source_error_(*state_,
                             luaL_loadbuffer(state_.get(), contents.data(), contents.size(),
                                             name.empty() ? nullptr : name.utf8().c_str()),
                             name);
    if (!loaded)
        return std::unexpected(std::move(loaded.error()));

    // The same virtual filename may now belong to a different content publication.
    for (auto& site : imageCalls_)
        if (site && site->source == name.utf8())
            site.reset();
    ByteArray compiledScript;
    lua_Writer writer = [](lua_State*, void const* data, std::size_t size, void* output) -> int {
        static_cast<ByteArray*>(output)->append(std::span(static_cast<char const*>(data), size));
        return 0;
    };
    if (lua_dump(state_.get(), writer, &compiledScript, false) != 0)
        return std::unexpected(LuaException("Failed to dump compiled Lua script"));
    lua_pop(state_.get(), 1);

    return compiledScript;
}

std::expected<ByteArray, StarException> LuaEngine::compile(String const& contents,
                                                           String const& name) {
    return compile(std::span(contents.utf8()), name);
}

std::expected<ByteArray, StarException> LuaEngine::compile(ByteArray const& contents,
                                                           String const& name) {
    return compile(contents.span(), name);
}

void LuaEngine::set_source_resolver(SourceResolver resolver) {
    sourceResolver_ = std::move(resolver);
    imageCalls_.fill({});
}

ImageScriptSource LuaEngine::image_source_(lua_State& from, String const& api) {
    // A callback can run on a coroutine. Never use the main stack or short_src.
    lua_Debug frame{};
    for (int level = 1; lua_getstack(&from, level, &frame); ++level) {
        if (!lua_getinfo(&from, "Sl", &frame) || !frame.source)
            return {};
        if (frame.what[0] == 'C')
            continue;
        std::string_view path(frame.source, frame.srclen);
        // Generated chunks (e.g. loadstring) are not the surrounding asset.
        if (path.starts_with('@') || path.starts_with('='))
            path.remove_prefix(1);
        if (!path.starts_with('/'))
            return {};
        auto index =
            (std::hash<std::string_view>{}(path) ^ std::hash<std::string_view>{}(api.utf8()) ^
             static_cast<std::size_t>(frame.currentline)) %
            imageCalls_.size();
        auto& slot = imageCalls_[index];
        if (!slot || slot->line != frame.currentline || slot->source != path ||
            slot->api != api.utf8()) {
            String source(path);
            auto provider = source_diagnostic_(source);
            slot = std::make_shared<ExceptionSummary::ImageCall const>(source.utf8(),
                                                                       frame.currentline,
                                                                       provider.utf8(), api.utf8());
        }
        return slot;
    }
    return {};
}

lua_Debug const& LuaEngine::debug_info(int level, String const& what) {
    lua_Debug& debug = debugInfo_ = lua_Debug();
    lua_getstack(state_.get(), level, &debug);
    lua_getinfo(state_.get(), what.utf8().c_str(), &debug);
    return debug;
}

std::optional<String> LuaEngine::script_source(int level) {
    lua_Debug info{};
    if (!lua_getstack(state_.get(), level, &info) || !lua_getinfo(state_.get(), "S", &info) ||
        !info.source)
        return {};
    return String(std::string_view(info.source));
}

std::expected<LuaString, StarException> LuaEngine::create_string(std::string_view str) {
    LuaStackRestore stack(*state_);
    if (!lua_checkstack(state_.get(), 3))
        return std::unexpected(LuaException("Exhausted the Lua stack while creating a string"));
    lua_pushcfunction(state_.get(), [](lua_State* state) {
        auto const& input = *static_cast<std::string_view const*>(lua_touserdata(state, 1));
        lua_pushlstring(state, input.data(), input.size());
        return 1;
    });
    lua_pushlightuserdata(state_.get(), &str);
    auto called = handle_error_(*state_, pcall_with_traceback_(*state_, 1, 1));
    if (!called)
        return std::unexpected(std::move(called.error()));
    auto handle = pop_handle_(*state_);
    if (!handle)
        return std::unexpected(std::move(handle.error()));
    return LuaString(lua_detail::LuaHandle(LuaEnginePtr(*this), *handle));
}

std::expected<LuaString, StarException> LuaEngine::create_string(String const& str) {
    return create_string(str.utf8());
}

std::expected<LuaTable, StarException> LuaEngine::create_table(int narr, int nrec) {
    LuaStackRestore stack(*state_);
    if (!lua_checkstack(state_.get(), 4))
        return std::unexpected(LuaException("Exhausted the Lua stack while creating a table"));
    lua_pushcfunction(state_.get(), [](lua_State* state) {
        lua_createtable(state, (int)lua_tointeger(state, 1), (int)lua_tointeger(state, 2));
        return 1;
    });
    lua_pushinteger(state_.get(), narr);
    lua_pushinteger(state_.get(), nrec);
    auto called = handle_error_(*state_, pcall_with_traceback_(*state_, 2, 1));
    if (!called)
        return std::unexpected(std::move(called.error()));
    auto handle = pop_handle_(*state_);
    if (!handle)
        return std::unexpected(std::move(handle.error()));
    return LuaTable(lua_detail::LuaHandle(LuaEnginePtr(*this), *handle));
}

std::expected<LuaThread, StarException> LuaEngine::create_thread() {
    LuaStackRestore stack(*state_);
    if (!lua_checkstack(state_.get(), 3))
        return std::unexpected(LuaException("Exhausted the Lua stack while creating a thread"));
    // Allocate and root the new coroutine in the same protected call.
    int handle = LUA_NOREF;
    lua_pushcfunction(state_.get(), [](lua_State* state) {
        auto& reference = *static_cast<int*>(lua_touserdata(state, 1));
        lua_newthread(state);
        reference = luaL_ref(state, LUA_REGISTRYINDEX);
        return 0;
    });
    lua_pushlightuserdata(state_.get(), &handle);
    auto called = handle_error_(*state_, pcall_with_traceback_(*state_, 1, 0));
    if (!called) {
        // A return hook can fail after luaL_ref has succeeded.
        luaL_unref(state_.get(), LUA_REGISTRYINDEX, handle);
        return std::unexpected(std::move(called.error()));
    }
    return LuaThread(lua_detail::LuaHandle(LuaEnginePtr(*this), handle));
}

std::expected<std::span<std::byte>, StarException> LuaEngine::allocate_userdata_(lua_State& state,
                                                                                 std::size_t size) {
    LuaStackRestore restore(state);
    if (!lua_checkstack(&state, 3))
        return std::unexpected(LuaException("Exhausted the Lua stack while allocating userdata"));
    lua_pushcfunction(&state, [](lua_State* state) {
        auto size = *static_cast<std::size_t const*>(lua_touserdata(state, 1));
        lua_newuserdatauv(state, size, 0);
        return 1;
    });
    lua_pushlightuserdata(&state, &size);
    auto allocated = handle_error_(state, pcall_with_traceback_(state, 1, 1));
    if (!allocated)
        return std::unexpected(std::move(allocated.error()));
    ++restore.top;
    return std::span(static_cast<std::byte*>(lua_touserdata(&state, -1)), size);
}

std::expected<void, StarException> LuaEngine::thread_push_function_(int threadIndex,
                                                                    int functionIndex) {
    if (!lua_checkstack(state_.get(), 1))
        return std::unexpected(LuaException("Exhausted the Lua stack while accessing a thread"));
    push_handle_(*state_, threadIndex);
    lua_State& thread = *lua_tothread(state_.get(), -1);
    lua_pop(state_.get(), 1);

    int status = lua_status(&thread);
    lua_Debug ar;
    if (status != LUA_OK || lua_getstack(&thread, 0, &ar) > 0 || lua_gettop(&thread) > 0)
        return std::unexpected(LuaException(
            Star::format("Cannot push function to active or errored thread with status {}",
                         status)));
    if (!lua_checkstack(&thread, 1))
        return std::unexpected(LuaException("Exhausted the Lua thread stack"));

    push_handle_(thread, functionIndex);
    return {};
}

LuaThread::Status LuaEngine::thread_status_(int handleIndex) {
    push_handle_(*state_, handleIndex);
    lua_State& thread = *lua_tothread(state_.get(), -1);
    lua_pop(state_.get(), 1);

    int status = lua_status(&thread);
    if (status != LUA_OK && status != LUA_YIELD)
        return LuaThread::Status::Error;

    lua_Debug ar;
    if (status == LUA_YIELD || lua_getstack(&thread, 0, &ar) > 0 || lua_gettop(&thread) > 0)
        return LuaThread::Status::Active;

    return LuaThread::Status::Dead;
}

std::expected<LuaContext, StarException> LuaEngine::create_context() {
    LuaStackRestore stack(*state_);
    if (!lua_checkstack(state_.get(), 3))
        return std::unexpected(LuaException("Exhausted the Lua stack while creating a context"));
    lua_pushcfunction(state_.get(), [](lua_State* state) {
        lua_newtable(state);
        lua_detail::shallow_copy(*state, 1, -1);
        // An escaped loader keeps its environment alive without a native registry root.
        lua_pushvalue(state, -1);
        lua_pushcclosure(state, context_loadstring_, 1);
        lua_setfield(state, -2, "loadstring");
        return 1;
    });
    lua_rawgeti(state_.get(), LUA_REGISTRYINDEX, scriptDefaultEnvRegistryId_);
    auto created = handle_error_(*state_, pcall_with_traceback_(*state_, 1, 1));
    if (!created)
        return std::unexpected(std::move(created.error()));
    auto handle = pop_handle_(*state_);
    if (!handle)
        return std::unexpected(std::move(handle.error()));
    return LuaContext(lua_detail::LuaHandle(LuaEnginePtr(*this), *handle));
}

void LuaEngine::release_handles_(lua_State& state) {
    if (handleFree_.empty() || !lua_checkstack(&state, 2))
        return;
    // Existing slots are overwritten without allocating or running finalizers.
    // Retain the queue capacity instead of allocating another batch next time.
    for (int handle : handleFree_)
        luaL_unref(&state, LUA_REGISTRYINDEX, handle);
    handleFree_.clear();
}

std::expected<void, StarException> LuaEngine::collect_garbage(std::optional<unsigned> steps) {
    performance::Span gc(steps ? performance::Metric::LuaGCStep : performance::Metric::LuaGCFull);
    LuaStackRestore stack(*state_);
    if (!lua_checkstack(state_.get(), 4))
        return std::unexpected(LuaException("Exhausted the Lua stack while collecting garbage"));
    struct Input {
        bool incremental;
        std::size_t bytes;
    } input{steps.has_value(), steps ? std::size_t(*steps) * 1024 : 0};
    bool running = lua_gc(state_.get(), LUA_GCISRUNNING);
    lua_pushcfunction(state_.get(), [](lua_State* state) {
        auto const& input = *static_cast<Input const*>(lua_touserdata(state, 1));
        if (input.incremental)
            lua_gc(state, LUA_GCSTEP, input.bytes);
        else
            lua_gc(state, LUA_GCCOLLECT);
        return 0;
    });
    lua_pushlightuserdata(state_.get(), &input);
    int status = pcall_with_traceback_(*state_, 1, 0);
    if (bool(lua_gc(state_.get(), LUA_GCISRUNNING)) != running)
        lua_gc(state_.get(), running ? LUA_GCRESTART : LUA_GCSTOP);
    return handle_error_(*state_, status);
}

void LuaEngine::set_auto_garbage_collection(bool enabled) {
    lua_gc(state_.get(), enabled ? LUA_GCRESTART : LUA_GCSTOP);
}

void LuaEngine::tune_auto_garbage_collection(float pause, float stepMultiplier) {
    lua_gc(state_.get(), LUA_GCPARAM, LUA_GCPPAUSE, static_cast<int>(std::round(pause * 100)));
    lua_gc(state_.get(), LUA_GCPARAM, LUA_GCPSTEPMUL,
           static_cast<int>(std::round(stepMultiplier * 100)));
}

std::size_t LuaEngine::memory_usage() const {
    return (std::size_t)lua_gc(state_.get(), LUA_GCCOUNT, 0) * 1024 +
           lua_gc(state_.get(), LUA_GCCOUNTB, 0);
}

std::expected<void, StarException> LuaEngine::install_bindings(lua_CFunction installer) {
    LuaStackRestore stack(*state_);
    if (!lua_checkstack(state_.get(), 3))
        return std::unexpected(LuaException("Exhausted the Lua stack while installing bindings"));
    lua_pushcfunction(state_.get(), installer);
    lua_rawgeti(state_.get(), LUA_REGISTRYINDEX, scriptDefaultEnvRegistryId_);
    return handle_error_(*state_, pcall_with_traceback_(*state_, 1, 0));
}

LuaEngine& LuaEngine::lua_engine_(lua_State& state) {
    return static_cast<std::reference_wrapper<LuaEngine>*>(lua_getextraspace(&state))->get();
}

void LuaEngine::count_hook_(lua_State* state, lua_Debug* ar) {
    if constexpr (Star::DEBUG_ENABLED) {
        Star::star_assert_failed((ar->event == LUA_HOOKCOUNT));
    }
    lua_checkstack(state, 4);

    auto& self = lua_engine_(*state);

    // If the instruction count is 0, that means in this sequence of calls,
    // we have not hit a debug hook yet.  Since we don't know the state of
    // the internal lua instruction counter at the start, we don't know how
    // many instructions have been executed, only that it is >= 1 and <=
    // instructionMeasureInterval_, so we pick the low estimate.
    if (self.instructionCount_ == 0)
        self.instructionCount_ = 1;
    else
        self.instructionCount_ += self.instructionMeasureInterval_;

    if (self.instructionLimit_ != 0 && self.instructionCount_ > self.instructionLimit_) {
        lua_pushlightuserdata(state, &gLuaInstructionLimitExceptionKey);
        lua_error(state);
    }

    if (self.profilingEnabled_) {
        // find bottom of the stack
        // ar will contain the stack info from the last call that returns 1
        int stackLevel = -1;
        while (lua_getstack(state, stackLevel + 1, ar) == 1)
            stackLevel++;

        // The only Lua calls while borrowing the tree are lua_getstack and
        // lua_getinfo("nS"): neither allocates nor runs Lua code or finalizers.
        // The maps keep their nodes alive, so traversal needs no extra ownership.
        std::optional<std::reference_wrapper<LuaProfileEntry>> parent;
        while (true) {
            // Get the 'n' name info and 'S' source info
            if (lua_getinfo(state, "nS", ar) == 0)
                break;

            auto source = bounded_array_text(ar->short_src);
            auto sourceLine = static_cast<unsigned>(ar->linedefined);
            auto findEntry = [&](auto& entries) -> LuaProfileEntry& {
                using Owner = typename std::remove_reference_t<decltype(entries)>::mapped_type;
                // Construct and initialize the owner only on insertion.
                struct OnInsert {
                    std::string_view source;
                    unsigned line;

                    operator Owner() const {
                        auto entry = [] {
                            if constexpr (std::same_as<Owner, std::unique_ptr<LuaProfileEntry>>)
                                return std::make_unique<LuaProfileEntry>();
                            else
                                return std::make_shared<LuaProfileEntry>();
                        }();
                        entry->source = source;
                        entry->sourceLine = line;
                        return entry;
                    }
                };
                return *entries
                            .try_emplace(std::tuple<String, unsigned>(source, sourceLine),
                                         OnInsert{source, sourceLine})
                            .first->second;
            };
            auto& entry = parent ? findEntry(parent->get().calls) : findEntry(self.profileEntries_);

            // metadata
            if (!entry.name && ar->name)
                entry.name = String(std::string_view(ar->name));
            if (!entry.nameScope && ar->namewhat[0] != '\0')
                entry.nameScope = String(std::string_view(ar->namewhat));

            // Only add time to the self time for the function we are actually
            // in, not parent functions
            ++entry.totalTime;
            if (stackLevel == 0)
                ++entry.selfTime;

            parent = std::ref(entry);
            if (lua_getstack(state, --stackLevel, ar) == 0)
                break;
        }
    }
}

void LuaEngine::push_callback_error_(lua_State& state, StarException const& error) {
    if (error.is<LuaInstructionLimitReached>()) {
        lua_pushlightuserdata(&state, &gLuaInstructionLimitExceptionKey);
    } else if (error.is<LuaRecursionLimitReached>()) {
        lua_pushlightuserdata(&state, &gLuaRecursionLimitExceptionKey);
    } else {
        auto diagnostic = Star::print_exception(ExceptionDiagnostic(error), true);
        lua_pushcfunction(&state, [](lua_State* state) {
            auto diagnostic = static_cast<char const*>(lua_touserdata(state, 1));
            luaL_where(state, 2);
            lua_pushstring(state, diagnostic);
            lua_concat(state, 2);
            return 1;
        });
        lua_pushlightuserdata(&state, const_cast<char*>(diagnostic.c_str()));
        // A finalizer/allocation failure must not inherit the callback's cause.
        if (lua_pcall(&state, 1, 1, 0) != LUA_OK)
            return;
    }
    remember_diagnostic_(state, -1, error.diagnostic_summary(),
                         error.is<LuaHostError>() ? std::optional<StarException>(error)
                                                  : std::nullopt);
}

std::optional<LuaEngine::DiagnosticKey> LuaEngine::diagnostic_key_(lua_State& state, int index) {
    if (lua_type(&state, index) == LUA_TSTRING) {
        std::size_t length;
        auto bytes = lua_tolstring(&state, index, &length);
        return std::string_view(bytes, length);
    }
    if (lua_islightuserdata(&state, index)) {
        if (auto identity = lua_touserdata(&state, index))
            return reinterpret_cast<std::uintptr_t>(identity);
    }
    return {};
}

std::optional<std::reference_wrapper<LuaEngine::DiagnosticTransport const>>
LuaEngine::find_diagnostic_entry_(lua_State& state, int index) const {
    auto key = diagnostic_key_(state, index);
    if (!key)
        return {};
    for (std::size_t i = 0; i < diagnosticCount_; ++i) {
        auto const& entry =
            diagnosticTransport_[(nextDiagnostic_ + diagnosticTransport_.size() - i - 1) %
                                 diagnosticTransport_.size()];
        if (std::holds_alternative<std::string_view>(*key)) {
            if (std::holds_alternative<std::string_view>(entry.key) &&
                std::get<std::string_view>(entry.key).data() ==
                    std::get<std::string_view>(*key).data())
                return std::cref(entry);
        } else if (entry.key == *key) {
            return std::cref(entry);
        }
    }
    if (!std::holds_alternative<std::string_view>(*key))
        return {};
    // Lua's error(message) can prepend a location to a caught native string.
    // Accept only a prefix verified against a live frame and the complete pinned
    // payload, never a guessed suffix or a parsed flattened exception/traceback.
    auto message = std::get<std::string_view>(*key);
    lua_Debug frame;
    for (int level = 0; lua_getstack(&state, level, &frame); ++level) {
        if (!lua_getinfo(&state, "Sl", &frame) || frame.currentline <= 0)
            continue;
        auto prefix = std::format("{}:{}: ", frame.short_src, frame.currentline);
        if (!message.starts_with(prefix))
            continue;
        auto payload = message.substr(prefix.size());
        for (std::size_t i = 0; i < diagnosticCount_; ++i) {
            auto const& entry =
                diagnosticTransport_[(nextDiagnostic_ + diagnosticTransport_.size() - i - 1) %
                                     diagnosticTransport_.size()];
            if (std::holds_alternative<std::string_view>(entry.key) &&
                std::get<std::string_view>(entry.key) == payload)
                return std::cref(entry);
        }
    }
    return {};
}

std::shared_ptr<ExceptionSummary const> LuaEngine::find_diagnostic_(lua_State& state,
                                                                    int index) const {
    auto entry = find_diagnostic_entry_(state, index);
    return entry ? entry->get().summary : nullptr;
}

void LuaEngine::remember_diagnostic_(lua_State& state, int index,
                                     std::shared_ptr<ExceptionSummary const> summary,
                                     std::optional<StarException> nonRecoverableError) {
    if ((!summary && !nonRecoverableError) || diagnosticStringsRegistryId_ == LUA_NOREF ||
        !lua_checkstack(&state, 4))
        return;
    auto key = diagnostic_key_(state, index);
    if (!key)
        return;
    index = lua_absindex(&state, index);
    struct Input {
        int registry;
        std::size_t slot;
    } input{diagnosticStringsRegistryId_, nextDiagnostic_};
    lua_pushcfunction(&state, [](lua_State* state) {
        auto& input = *static_cast<Input*>(lua_touserdata(state, 2));
        lua_rawgeti(state, LUA_REGISTRYINDEX, input.registry);
        lua_pushvalue(state, 1);
        lua_rawseti(state, -2, static_cast<lua_Integer>(input.slot + 1));
        return 0;
    });
    lua_pushvalue(&state, index);
    lua_pushlightuserdata(&state, &input);
    int result = lua_pcall(&state, 2, 0, 0);
    if (result != LUA_OK) {
        lua_pop(&state, 1);
        return;
    }
    diagnosticTransport_[nextDiagnostic_] = {*key, std::move(summary),
                                             std::move(nonRecoverableError)};
    nextDiagnostic_ = (nextDiagnostic_ + 1) % diagnosticTransport_.size();
    diagnosticCount_ = std::min(diagnosticCount_ + 1, diagnosticTransport_.size());
}

ExceptionSummary LuaEngine::capture_diagnostic_(lua_State& from, lua_State& state, int index,
                                                ExceptionSummaryKind kind) const {
    auto inherited =
        kind == ExceptionSummaryKind::ScriptRuntime ? find_diagnostic_(state, index) : nullptr;
    ExceptionSummary summary;
    if (inherited) {
        summary = *inherited;
    } else {
        summary.kind = kind;
        summary.category =
            kind == ExceptionSummaryKind::ScriptSyntax ? "Lua syntax error" : "Lua runtime error";
        if (lua_type(&state, index) == LUA_TSTRING) {
            std::size_t length = 0;
            auto reason = lua_tolstring(&state, index, &length);
            summary.reason.assign(reason, length);
        } else {
            summary.reason = "<unknown error>";
        }
    }
    if (lua_islightuserdata(&state, index)) {
        auto sentinel = lua_touserdata(&state, index);
        if (sentinel == &gLuaInstructionLimitExceptionKey ||
            sentinel == &gLuaRecursionLimitExceptionKey) {
            summary.kind = ExceptionSummaryKind::ScriptRuntime;
            summary.category = sentinel == &gLuaInstructionLimitExceptionKey
                                   ? "LuaInstructionLimitReached"
                                   : "LuaRecursionLimitReached";
            summary.reason = sentinel == &gLuaInstructionLimitExceptionKey
                                 ? "Lua instruction limit reached"
                                 : "Lua recursion limit reached";
        }
    }
    lua_Debug frame;
    for (int level = 0; lua_getstack(&from, level, &frame); ++level) {
        if (!lua_getinfo(&from, "Sl", &frame) || !frame.source ||
            std::string_view(frame.what) == "C")
            continue;
        std::string source(frame.source, frame.srclen);
        auto existing = std::ranges::find_if(summary.locations, [&](auto const& location) {
            return location.source == source;
        });
        if (std::ranges::any_of(summary.locations, [&](auto const& location) {
                return location.source == source && location.line == frame.currentline;
            }))
            continue;
        auto provider = existing != summary.locations.end()
                            ? existing->provider
                            : source_diagnostic_(String(source)).take_utf8();
        summary.locations.push_back({std::move(source), frame.currentline, std::move(provider)});
    }
    return summary;
}

void LuaEngine::begin_diagnostic_scope_() {
    if (diagnosticDepth_++ != 0 || diagnosticCount_ == 0)
        return;
    // Only a previous failure makes this loop run. Successful calls allocate no
    // summary metadata and do not scan an empty transport.
    bool clearRoots = lua_checkstack(state_.get(), 2);
    if (clearRoots)
        lua_rawgeti(state_.get(), LUA_REGISTRYINDEX, diagnosticStringsRegistryId_);
    for (std::size_t i = 0; i < diagnosticCount_; ++i) {
        diagnosticTransport_[i] = {};
        if (clearRoots) {
            lua_pushnil(state_.get());
            lua_rawseti(state_.get(), -2, static_cast<lua_Integer>(i + 1));
        }
    }
    if (clearRoots)
        lua_pop(state_.get(), 1);
    diagnosticCount_ = 0;
    nextDiagnostic_ = 0;
}

void LuaEngine::end_diagnostic_scope_() {
    --diagnosticDepth_;
}

std::expected<void, StarException> LuaEngine::handle_error_(lua_State& state, int res) {
    if (res == LUA_OK)
        return {};
    auto entry = find_diagnostic_entry_(state, -1);
    auto nonRecoverableError = entry ? entry->get().nonRecoverableError : std::nullopt;
    auto summary = capture_diagnostic_(state, state, -1,
                                       res == LUA_ERRSYNTAX ? ExceptionSummaryKind::ScriptSyntax
                                                            : ExceptionSummaryKind::ScriptRuntime);
    if (nonRecoverableError) {
        lua_pop(&state, 1);
        return std::unexpected(std::move(*nonRecoverableError).with_summary(std::move(summary)));
    }
    if (lua_islightuserdata(&state, -1)) {
        void* error = lua_touserdata(&state, -1);
        if (error == &gLuaInstructionLimitExceptionKey) {
            lua_pop(&state, 1);
            return std::unexpected(LuaInstructionLimitReached().with_summary(std::move(summary)));
        }
        if (error == &gLuaRecursionLimitExceptionKey) {
            lua_pop(&state, 1);
            return std::unexpected(LuaRecursionLimitReached().with_summary(std::move(summary)));
        }
    }
    if (lua_type(&state, -1) == LUA_TNUMBER) {
        // Numeric Lua error objects are string-coerced just as before, but the
        // coercion may collect garbage and run a user finalizer.
        lua_pushcfunction(&state, [](lua_State* state) {
            lua_tolstring(state, 1, nullptr);
            lua_pushvalue(state, 1);
            return 1;
        });
        lua_insert(&state, -2);
        int converted = lua_pcall(&state, 1, 1, 0);
        if (converted != LUA_OK)
            res = converted;
        summary = capture_diagnostic_(state, state, -1, ExceptionSummaryKind::ScriptRuntime);
    }
    String error = lua_type(&state, -1) == LUA_TSTRING
                       ? Star::format("Error code {}, {}", res, lua_tostring(&state, -1))
                       : Star::format("Error code {}, <unknown error>", res);
    lua_pop(&state, 1);
    if (error.utf8().ends_with("<eof>"))
        return std::unexpected(
            LuaIncompleteStatementException(error.take_utf8()).with_summary(std::move(summary)));
    return std::unexpected(LuaException(error.take_utf8()).with_summary(std::move(summary)));
}

std::expected<void, StarException> LuaEngine::handle_source_error_(lua_State& state, int res,
                                                                   String const& source) {
    auto result = handle_error_(state, res);
    if (!result) {
        auto summary = *result.error().diagnostic_summary();
        auto diagnostic = source_diagnostic_(source);
        if (std::ranges::none_of(summary.locations, [&](auto const& location) {
                return location.source == source.utf8();
            }))
            summary.locations.insert(summary.locations.begin(),
                                     {source.utf8(), -1, diagnostic.utf8()});
        auto error = std::move(result.error()).with_summary(std::move(summary));
        if (!diagnostic.empty())
            error = std::move(error).with_context(
                Star::format("Lua source '{}': {}", source, diagnostic));
        return std::unexpected(std::move(error));
    }
    return result;
}

int LuaEngine::pcall_with_traceback_(lua_State& state, int nargs, int nresults) {
    // Standalone table operations can enter user code through metamethods.
    auto invocation = enter_host_();
    release_handles_(state);
    begin_diagnostic_scope_();
    int msghPosition = lua_gettop(&state) - nargs;
    lua_rawgeti(&state, LUA_REGISTRYINDEX, pcallTracebackMessageHandlerRegistryId_);
    lua_insert(&state, msghPosition);
    int ret = lua_pcall(&state, nargs, nresults, msghPosition);
    lua_remove(&state, msghPosition);
    release_handles_(state);
    end_diagnostic_scope_();
    return ret;
}

String LuaEngine::source_diagnostic_(String const& source) const noexcept {
    if (!sourceResolver_ || source.empty())
        return {};
    auto diagnostic = sourceResolver_(source);
    if (diagnostic)
        return std::move(*diagnostic);
    return {};
}

void LuaEngine::append_source_diagnostics_(lua_State& from, lua_State& to,
                                           ExceptionSummary const& summary) const noexcept {
    if (!sourceResolver_)
        return;
    String diagnostics;
    StringSet sources;
    lua_Debug frame;
    for (int level = 0; lua_getstack(&from, level, &frame); ++level) {
        // "S" only reads the live frame, without pushing a function or invoking Lua.
        if (!lua_getinfo(&from, "S", &frame) || !frame.source)
            continue;
        String source(std::string_view(frame.source, frame.srclen));
        if (!sources.insert(source).second)
            continue;
        auto location = std::ranges::find_if(summary.locations, [&](auto const& location) {
            return location.source == source.utf8();
        });
        auto provider = location == summary.locations.end() ? source_diagnostic_(source)
                                                            : String(location->provider);
        if (provider.empty())
            continue;
        diagnostics += "\n  ";
        diagnostics += source;
        diagnostics += ": ";
        diagnostics += provider;
    }
    if (diagnostics.empty() || !lua_checkstack(&to, 3))
        return;
    diagnostics = "\nLua source providers:" + diagnostics;
    // Keep host ownership outside the protected C callback. Any Lua allocation
    // or finalizer error during the push/concat returns through pcall, not through
    // C++ destructors. Keep the original traceback if enrichment fails.
    lua_pushcfunction(&to, [](lua_State* state) {
        auto const& diagnostic = *static_cast<String const*>(lua_touserdata(state, 2));
        lua_pushvalue(state, 1);
        lua_pushlstring(state, diagnostic.utf8().data(), diagnostic.utf8().size());
        lua_concat(state, 2);
        return 1;
    });
    lua_pushvalue(&to, -2);
    lua_pushlightuserdata(&to, &diagnostics);
    if (lua_pcall(&to, 2, 1, 0) == LUA_OK)
        lua_replace(&to, -2);
    else
        lua_pop(&to, 1);
}

int LuaEngine::coresume_with_traceback_(lua_State* state) {
    lua_State* co = lua_tothread(state, 1);
    if (!co) {
        lua_checkstack(state, 2);
        lua_pushboolean(state, 0);
        lua_pushliteral(state, "bad argument #1 to 'resume' (thread expected)");
        return 2;
    }

    int args = lua_gettop(state) - 1;
    lua_checkstack(co, args);
    if (lua_status(co) == LUA_OK && lua_gettop(co) == 0) {
        lua_checkstack(state, 2);
        lua_pushboolean(state, 0);
        lua_pushliteral(state, "cannot resume dead coroutine");
        return 2;
    }

    lua_xmove(state, co, args);
    int res = 0;
    int status = lua_resume(co, state, args, &res);
    if (status == LUA_OK || status == LUA_YIELD) {
        lua_checkstack(state, res + 1);
        lua_pushboolean(state, 1);
        lua_xmove(co, state, res);
        return res + 1;
    } else {
        lua_checkstack(state, 2);
        lua_pushboolean(state, 0);
        propagate_error_with_traceback_(*co, *state);
        return 2;
    }
}

void LuaEngine::propagate_error_with_traceback_(lua_State& from, lua_State& to) {
    lua_checkstack(&to, 4);
    lua_xmove(&from, &to, 1);
    lua_pushcfunction(&to, [](lua_State* state) {
        auto& from = *static_cast<lua_State*>(lua_touserdata(state, 2));
        auto& self = lua_engine_(*state);
        if (lua_type(state, 1) == LUA_TNUMBER)
            lua_tolstring(state, 1, nullptr);
        {
            auto entry = self.find_diagnostic_entry_(*state, 1);
            auto nonRecoverableError = entry ? entry->get().nonRecoverableError : std::nullopt;
            auto summary = std::make_shared<ExceptionSummary const>(
                self.capture_diagnostic_(from, *state, 1, ExceptionSummaryKind::ScriptRuntime));
            self.remember_diagnostic_(*state, 1, std::move(summary),
                                      std::move(nonRecoverableError));
        }
        if (auto error = lua_tostring(state, 1)) {
            luaL_traceback(state, &from, error, 0);
            if (auto entry = self.find_diagnostic_entry_(*state, 1)) {
                auto summary = entry->get().summary;
                auto nonRecoverableError = entry->get().nonRecoverableError;
                if (summary)
                    self.append_source_diagnostics_(from, *state, *summary);
                self.remember_diagnostic_(*state, -1, std::move(summary),
                                          std::move(nonRecoverableError));
            }
        } else {
            lua_pushvalue(state, 1);
        }
        return 1;
    });
    lua_insert(&to, -2);
    lua_pushlightuserdata(&to, &from);
    // A traceback allocation failure is itself the outgoing error object.
    (void)lua_pcall(&to, 2, 1, 0);
}

std::size_t LuaEngine::string_length_(int handleIndex) {
    push_handle_(*state_, handleIndex);
    std::size_t len = 0;
    lua_tolstring(state_.get(), -1, &len);
    lua_pop(state_.get(), 1);
    return len;
}

String LuaEngine::string_(int handleIndex) {
    push_handle_(*state_, handleIndex);
    std::size_t length = 0;
    auto data = lua_tolstring(state_.get(), -1, &length);
    lua_pop(state_.get(), 1);
    return String(std::string_view(data, length));
}

StringView LuaEngine::string_view_(int handleIndex) {
    push_handle_(*state_, handleIndex);
    std::size_t length = 0;
    auto data = lua_tolstring(state_.get(), -1, &length);
    lua_pop(state_.get(), 1);
    return StringView(std::string_view(data, length));
}

std::expected<std::optional<LuaTable>, StarException>
LuaEngine::table_get_metatable_(int handleIndex) {
    LuaStackRestore stack(*state_);
    if (!lua_checkstack(state_.get(), 2))
        return std::unexpected(LuaException("Exhausted the Lua stack while getting a metatable"));
    push_handle_(*state_, handleIndex);
    if (lua_getmetatable(state_.get(), -1) == 0)
        return std::optional<LuaTable>();
    auto handle = pop_handle_(*state_);
    if (!handle)
        return std::unexpected(std::move(handle.error()));
    return LuaTable(lua_detail::LuaHandle(LuaEnginePtr(*this), *handle));
}

std::expected<void, StarException> LuaEngine::table_set_metatable_(int handleIndex,
                                                                   LuaTable const& table) {
    if (&table.engine() != this)
        return std::unexpected(
            LuaException("lua reference values cannot be shared between engines"));
    if (!lua_checkstack(state_.get(), 2))
        return std::unexpected(LuaException("Exhausted the Lua stack while setting a metatable"));
    push_handle_(*state_, handleIndex);
    push_handle_(*state_, table.handle_index());
    lua_setmetatable(state_.get(), -2);
    lua_pop(state_.get(), 1);
    return {};
}

std::expected<void, StarException>
LuaEngine::set_context_require_(int handleIndex, LuaContext::RequireFunction requireFunction) {
    LuaStackRestore stack(*state_);
    if (!lua_checkstack(state_.get(), 4))
        return std::unexpected(LuaException("Exhausted the Lua stack while installing require"));

    auto invokeRequire = [](lua_State* state) {
        {
            auto invoke = [state]() -> std::expected<void, StarException> {
                if (!lua_checkstack(state, 2))
                    return std::unexpected(
                        LuaException("Exhausted the Lua stack while invoking require"));
                auto& require = *static_cast<LuaContext::RequireFunction*>(
                    lua_touserdata(state, lua_upvalueindex(1)));
                auto& self = lua_engine_(*state);
                if (lua_gettop(state) == 0)
                    return std::unexpected(LuaException("require expects a module name"));
                LuaStack stack(self, *state);
                auto module = stack.value(-1);
                if (!module.is<LuaString>())
                    return std::unexpected(
                        LuaConversionException("require expects a string module name"));
                auto moduleName = module.string_view();
                lua_pushvalue(state, lua_upvalueindex(2));
                if (!require)
                    return std::unexpected(
                        LuaException("Cannot invoke an empty Lua require function"));
                return require(stack.value(-1), moduleName);
            };
            auto result = invoke();
            if (result)
                return 0;
            lua_settop(state, 0);
            lua_engine_(*state).push_callback_error_(*state, result.error());
        }
        // Every context, value and diagnostic has been released before longjmp.
        return lua_error(state);
    };

    struct Input {
        std::reference_wrapper<LuaContext::RequireFunction> function;
        int metatable;
        lua_CFunction invoke;
    };
    Input input{std::ref(requireFunction), requireFunctionMetatableRegistryId_, invokeRequire};
    lua_pushcfunction(state_.get(), [](lua_State* state) {
        auto& input = *static_cast<Input*>(lua_touserdata(state, 2));
        new (lua_newuserdatauv(state, sizeof(LuaContext::RequireFunction), 0))
            LuaContext::RequireFunction(std::move(input.function.get()));
        lua_rawgeti(state, LUA_REGISTRYINDEX, input.metatable);
        lua_setmetatable(state, -2);
        lua_pushvalue(state, 1);
        lua_pushcclosure(state, input.invoke, 2);
        lua_detail::raw_set_field(*state, 1, "require");
        return 0;
    });
    push_handle_(*state_, handleIndex);
    lua_pushlightuserdata(state_.get(), &input);
    return handle_error_(*state_, pcall_with_traceback_(*state_, 2, 0));
}

std::expected<int, StarException> LuaEngine::context_eval_(int handleIndex, String const& lua,
                                                           int nresults) {
    int top = lua_gettop(state_.get());
    if (!lua_checkstack(state_.get(), nresults == LUA_MULTRET ? 2 : std::max(2, nresults + 1)))
        return std::unexpected(LuaException("Exhausted the Lua stack while evaluating a script"));
    auto expression = "return " + lua;
    auto load = [&](String const& source) {
        auto const& bytes = source.utf8();
        return luaL_loadbuffer(state_.get(), bytes.data(), bytes.size(), bytes.c_str());
    };
    int loadResult = load(expression);
    if (loadResult == LUA_ERRSYNTAX) {
        lua_pop(state_.get(), 1);
        loadResult = load(lua);
    }
    if (auto loaded = handle_error_(*state_, loadResult); !loaded)
        return std::unexpected(std::move(loaded.error()));
    push_handle_(*state_, handleIndex);
    lua_setupvalue(state_.get(), -2, 1);
    if (auto entered = increment_recursion_level_(); !entered)
        return std::unexpected(std::move(entered.error()));
    performance::Span call(performance::Metric::LuaCall);
    int result = pcall_with_traceback_(*state_, 0, nresults);
    decrement_recursion_level_();
    if (auto called = handle_error_(*state_, result); !called)
        return std::unexpected(std::move(called.error()));
    return lua_gettop(state_.get()) - top;
}

std::expected<void, StarException> LuaEngine::push_context_path_(int handleIndex,
                                                                 std::string_view path) {
    if (!lua_checkstack(state_.get(), 4))
        return std::unexpected(
            LuaException("Exhausted the Lua stack while reading a context path"));
    lua_pushcfunction(state_.get(), [](lua_State* state) {
        auto path = *static_cast<std::string_view const*>(lua_touserdata(state, 2));
        lua_pop(state, 1);
        while (auto key = take_path_prefix(path)) {
            lua_pushlstring(state, key->data(), key->size());
            if (lua_gettable(state, -2) != LUA_TTABLE) {
                lua_pushnil(state);
                return 1;
            }
            lua_remove(state, -2);
        }
        lua_pushlstring(state, path.data(), path.size());
        lua_gettable(state, -2);
        return 1;
    });
    push_handle_(*state_, handleIndex);
    lua_pushlightuserdata(state_.get(), &path);
    return handle_error_(*state_, pcall_with_traceback_(*state_, 2, 1));
}

std::expected<void, StarException> LuaEngine::set_context_path_(int handleIndex,
                                                                std::string_view path) {
    if (!lua_checkstack(state_.get(), 4))
        return std::unexpected(
            LuaException("Exhausted the Lua stack while setting a context path"));
    lua_pushcfunction(state_.get(), [](lua_State* state) {
        // Argument 1 is the value to assign; argument 2 is the first table.
        auto path = *static_cast<std::string_view const*>(lua_touserdata(state, 3));
        lua_pop(state, 1);
        while (auto key = take_path_prefix(path)) {
            lua_pushlstring(state, key->data(), key->size());
            int type = lua_gettable(state, -2);
            if (type == LUA_TNIL) {
                lua_pop(state, 1);
                lua_newtable(state);
                lua_pushlstring(state, key->data(), key->size());
                lua_pushvalue(state, -2);
                lua_settable(state, -4);
            } else if (type != LUA_TTABLE) {
                return luaL_error(state, "Sub-path in set_path is not nil and is not a table");
            }
            lua_remove(state, -2);
        }
        lua_pushlstring(state, path.data(), path.size());
        lua_pushvalue(state, 1);
        lua_settable(state, -3);
        return 0;
    });
    lua_insert(state_.get(), -2);
    push_handle_(*state_, handleIndex);
    lua_pushlightuserdata(state_.get(), &path);
    return handle_error_(*state_, pcall_with_traceback_(*state_, 3, 0));
}

std::expected<int, StarException> LuaEngine::pop_handle_(lua_State& state) {
    LuaStackRestore stack(state);
    --stack.top;
    if (!lua_checkstack(&state, 3))
        return std::unexpected(
            LuaException("Exhausted the Lua stack while acquiring a registry reference"));
    lua_pushcfunction(&state, [](lua_State* state) {
        lua_pushvalue(state, 1);
        int reference = luaL_ref(state, LUA_REGISTRYINDEX);
        lua_pushinteger(state, reference);
        return 1;
    });
    lua_insert(&state, -2);
    auto acquired = handle_error_(state, pcall_with_traceback_(state, 1, 1));
    if (!acquired)
        return std::unexpected(std::move(acquired.error()));
    return (int)lua_tointeger(&state, -1);
}

void LuaEngine::push_handle_(lua_State& state, int handleIndex) {
    lua_rawgeti(&state, LUA_REGISTRYINDEX, handleIndex);
}

int LuaEngine::WrappedFunction::invoke(lua_State* state) {
    auto& binding = *static_cast<WrappedFunction*>(lua_touserdata(state, lua_upvalueindex(1)));
    auto& self = lua_engine_(*state);
    {
        performance::Span callback(performance::Metric::LuaCallback);
        auto invoke = [&]() -> std::expected<int, StarException> {
            if (!binding.function)
                return std::unexpected(LuaException("Cannot invoke an empty Lua callback"));
            for (int i = 1, count = lua_gettop(state); i <= count; ++i) {
                if (auto valid = validate_native_lua_value(*state, i); !valid)
                    return std::unexpected(std::move(valid.error()));
            }
            if (ImageScriptScope::current()) {
                ImageScriptScope nested({});
                return binding(LuaStack(self, *state));
            }
            return binding(LuaStack(self, *state));
        };
        auto result = invoke();
        if (result)
            return *result;
        lua_settop(state, 0);
        self.push_callback_error_(*state, result.error());
    }
    return lua_error(state);
}

std::expected<void, StarException>
LuaConverter<lua_detail::LuaWrappedFunction>::from(LuaStack stack,
                                                   lua_detail::LuaWrappedFunction function) {
    auto& state = stack.state();
    if (!lua_checkstack(&state, 3))
        return std::unexpected(LuaException("Exhausted the Lua stack while creating a function"));
    LuaEngine::WrappedFunction input{std::move(function), {}};
    lua_pushlightuserdata(&state, &input);
    return stack.call(
        [](lua_State* state) {
            auto& input = *static_cast<LuaEngine::WrappedFunction*>(lua_touserdata(state, 1));
            lua_rawgeti(state, LUA_REGISTRYINDEX,
                        LuaEngine::lua_engine_(*state).wrappedFunctionMetatableRegistryId_);
            LuaEngine::WrappedFunction::push(*state, 2, input.function, input.lifetime);
            return 1;
        },
        1, 1);
}

std::expected<LuaFunction, StarException>
LuaEngine::create_wrapped_function(lua_detail::LuaWrappedFunction function) {
    LuaStackRestore restore(*state_);
    auto created = LuaStack(*this, *state_).push(std::move(function));
    if (!created)
        return std::unexpected(std::move(created.error()));

    auto handle = pop_handle_(*state_);
    if (!handle)
        return std::unexpected(std::move(handle.error()));
    return LuaFunction(lua_detail::LuaHandle(LuaEnginePtr(*this), *handle));
}

std::expected<LuaFunction, StarException> LuaEngine::create_raw_function(lua_CFunction function) {
    if (!function)
        return std::unexpected(
            LuaException("Cannot create a Lua function from a null function pointer"));
    if (!lua_checkstack(state_.get(), 2))
        return std::unexpected(LuaException("Exhausted the Lua stack while creating a C function"));

    lua_pushcfunction(state_.get(), function);
    auto handle = pop_handle_(*state_);
    if (!handle)
        return std::unexpected(std::move(handle.error()));
    return LuaFunction(lua_detail::LuaHandle(LuaEnginePtr(*this), *handle));
}

int LuaEngine::context_loadstring_(lua_State* state) {
    auto& engine = lua_engine_(*state);
    {
        auto compile = [&]() -> std::expected<void, StarException> {
            if (!lua_checkstack(state, 2))
                return std::unexpected(
                    LuaException("Exhausted the Lua stack while loading a function"));
            LuaStack stack(engine, *state);
            // Validate even unused trailing arguments, as for other native callbacks.
            for (int i = 1, count = stack.top(); i <= count; ++i) {
                if (auto valid = validate_native_lua_value(*state, i); !valid)
                    return std::unexpected(std::move(valid.error()));
            }

            auto source = stack.value(1);
            String convertedSource;
            std::string_view contents;
            if (source.is<LuaString>()) {
                contents = source.string_view().utf8();
            } else {
                auto converted = source.to<String>();
                if (!converted)
                    return std::unexpected(std::move(converted.error()));
                convertedSource = std::move(*converted);
                contents = convertedSource.utf8();
            }

            String name = "loadstring";
            if (auto arg = stack.value(2); !arg.is<LuaNilType>()) {
                name += ": ";
                if (arg.is<LuaString>()) {
                    name += arg.string_view();
                } else {
                    auto converted = arg.to<std::optional<String>>();
                    if (!converted)
                        return std::unexpected(std::move(converted.error()));
                    name += **converted;
                }
            }

            int environment = lua_upvalueindex(1);
            if (auto arg = stack.value(3); !arg.is<LuaNilType>()) {
                if (!arg.is<LuaTable>())
                    return std::unexpected(conversion_error_<std::optional<LuaTable>>());
                environment = arg.index();
            }

            // Only an explicit true opts this chunk into strict loop controls.
            bool strictLoops = lua_isboolean(state, 4) && lua_toboolean(state, 4);
            int status = luaL_loadbufferx(state, contents.data(), contents.size(),
                                          name.utf8().c_str(), strictLoops ? "ts" : "t");
            auto loaded = engine.handle_source_error_(*state, status, name);
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            lua_pushvalue(state, environment);
            lua_setupvalue(state, -2, 1);
            return {};
        };
        auto loaded = compile();
        if (loaded)
            return 1;
        lua_settop(state, 0);
        engine.push_callback_error_(*state, loaded.error());
    }
    return lua_error(state);
}

std::expected<void, StarException> LuaEngine::push_lua_value_(lua_State& state,
                                                              LuaValue const& luaValue) {
    if (!lua_checkstack(&state, 1))
        return std::unexpected(LuaException("Exhausted the Lua stack while pushing a value"));
    return std::visit(
        [&engine = *this, &state](auto const& value) -> std::expected<void, StarException> {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, LuaNilType>) {
                lua_pushnil(&state);
            } else if constexpr (std::is_same_v<T, LuaBoolean>) {
                lua_pushboolean(&state, value);
            } else if constexpr (std::is_same_v<T, LuaInt>) {
                lua_pushinteger(&state, value);
            } else if constexpr (std::is_same_v<T, LuaFloat>) {
                lua_pushnumber(&state, value);
            } else {
                if (&value.engine() != &engine)
                    return std::unexpected(
                        LuaException("lua reference values cannot be shared between engines"));
                engine.push_handle_(state, value.handle_index());
            }
            return {};
        },
        luaValue);
}

std::expected<void, StarException> LuaEngine::increment_recursion_level_() {
    // We reset the instruction count and profiling timing only on the *top
    // level* function entrance, not on recursive entrances.
    if (recursionLevel_ == 0) {
        instructionCount_ = 0;
    }

    if (recursionLimit_ != 0 && recursionLevel_ == recursionLimit_)
        return std::unexpected(LuaRecursionLimitReached());

    ++recursionLevel_;
    return {};
}

void LuaEngine::decrement_recursion_level_() {
    if constexpr (Star::DEBUG_ENABLED) {
        Star::star_assert_failed((recursionLevel_ != 0));
    }
    --recursionLevel_;
}

void LuaEngine::update_count_hook_() {
    if (instructionLimit_ || profilingEnabled_)
        lua_sethook(state_.get(), &LuaEngine::count_hook_, LUA_MASKCOUNT,
                    instructionMeasureInterval_);
    else
        lua_sethook(state_.get(), &LuaEngine::count_hook_, 0, 0);
}

int LuaEngine::gLuaInstructionLimitExceptionKey = 0;
int LuaEngine::gLuaRecursionLimitExceptionKey = 0;

void lua_detail::raw_set_field(lua_State& state, int index, std::string_view key) {
    lua_checkstack(&state, 1);

    int absTableIndex = lua_absindex(&state, index);
    lua_pushlstring(&state, key.data(), key.size());

    // Move the newly pushed key to the secont to top spot, leaving the value in
    // the top spot.
    lua_insert(&state, -2);

    // Pops the value and the key
    lua_rawset(&state, absTableIndex);
}

void lua_detail::shallow_copy(lua_State& state, int sourceIndex, int targetIndex) {
    lua_checkstack(&state, 3);

    int absSourceIndex = lua_absindex(&state, sourceIndex);
    int absTargetIndex = lua_absindex(&state, targetIndex);

    lua_pushnil(&state);
    while (lua_next(&state, absSourceIndex) != 0) {
        lua_pushvalue(&state, -2);
        lua_insert(&state, -2);
        lua_rawset(&state, absTargetIndex);
    }
}

std::expected<void, StarException>
lua_detail::insert_json_metatable(LuaEngine& engine, LuaTable const& table, Json::Type type) {
    LuaStackRestore restore(*engine.state_);
    LuaStack stack(engine, *engine.state_);
    if (auto pushed = stack.push(table); !pushed)
        return std::unexpected(std::move(pushed.error()));
    return stack.value(-1).set_json_metatable(type);
}

std::expected<LuaTable, StarException> lua_detail::json_container_to_table(LuaEngine& engine,
                                                                           Json const& container) {
    if (!container.is_type(Json::Type::Array) && !container.is_type(Json::Type::Object))
        return std::unexpected(LuaException("jsonContainerToTable called on improper json type"));
    auto result = engine.lua_from(container);
    if (!result)
        return std::unexpected(std::move(result.error()));
    return std::move(std::get<LuaTable>(*result));
}

std::expected<LuaEngine::JsonTable, StarException> LuaEngine::read_json_table_(lua_State& state,
                                                                               int index) {
    LuaStackRestore restore(state);
    if (!lua_checkstack(&state, 8))
        return std::unexpected(LuaException("Exhausted the Lua stack while reading JSON"));

    // Only the metadata lookup can invoke user metamethods. Keep it protected;
    // all C++ JSON ownership remains outside Lua's longjmp boundary.
    lua_pushcfunction(&state, [](lua_State* state) {
        if (!lua_getmetatable(state, 1)) {
            lua_pushnil(state);
            lua_pushnil(state);
        } else {
            lua_getfield(state, -1, "__typehint");
            lua_getfield(state, -2, "__nils");
        }
        return 2;
    });
    lua_pushvalue(&state, index);
    auto metadata = handle_error_(state, pcall_with_traceback_(state, 1, 2));
    if (!metadata)
        return std::unexpected(std::move(metadata.error()));
    auto hint = LuaStack(*this, state).read<std::optional<int>>(-2);
    if (!hint)
        return std::unexpected(std::move(hint.error()));
    int typeHint = hint->value_or(0);
    int nilsIndex = lua_gettop(&state);
    if (!lua_isnil(&state, nilsIndex) && !lua_istable(&state, nilsIndex))
        return std::unexpected(LuaConversionException("JSON null tracking value is not a table"));

    JsonObject stringEntries;
    struct Entry {
        unsigned index;
        std::size_t order;
        Json value;
    };
    SmallList<Entry, 4> intEntries;
    intEntries.reserve(lua_rawlen(&state, index));
    bool ordered = true;
    auto visit = [&](int tableIndex, bool nulls) -> std::expected<bool, StarException> {
        LuaStackRestore cursorRestore(state);
        lua_pushnil(&state);
        int cursor = lua_gettop(&state);
        while (true) {
            lua_pushcfunction(&state, [](lua_State* state) { return lua_next(state, 1) ? 2 : 0; });
            lua_pushvalue(&state, tableIndex);
            lua_pushvalue(&state, cursor);
            auto next = handle_error_(state, pcall_with_traceback_(state, 2, LUA_MULTRET));
            if (!next)
                return std::unexpected(std::move(next.error()));
            lua_remove(&state, cursor);
            if (lua_gettop(&state) < cursor)
                return true;
            // Preserve the native boundary's error precedence even when the value
            // is ignored by null tracking or a different value cannot become JSON.
            for (int position : {cursor, cursor + 1}) {
                auto representable = validate_native_lua_value(state, position);
                if (!representable)
                    return std::unexpected(std::move(representable.error()));
            }
            Json value;
            if (!nulls) {
                auto converted = stack_to_json_<Json>(LuaStack(*this, state).value(cursor + 1));
                if (!converted)
                    return std::unexpected(std::move(converted.error()));
                if (!*converted)
                    return false;
                value = std::move(**converted);
            }
            int keyType = lua_type(&state, cursor);
            if (keyType == LUA_TNUMBER) {
                LuaValue key = lua_isinteger(&state, cursor)
                                   ? LuaValue(lua_tointeger(&state, cursor))
                                   : LuaValue(lua_tonumber(&state, cursor));
                if (auto integer = lua_detail::as_integer(key)) {
                    unsigned keyIndex = static_cast<unsigned>(*integer);
                    if (!intEntries.empty() && intEntries.back().index >= keyIndex)
                        ordered = false;
                    intEntries.push_back({keyIndex, intEntries.size(), std::move(value)});
                } else {
                    stringEntries[String(Star::to_string(lua_tonumber(&state, cursor)))] =
                        std::move(value);
                }
            } else if (keyType == LUA_TSTRING) {
                std::size_t size;
                char const* data = lua_tolstring(&state, cursor, &size);
                stringEntries[String(std::string_view(data, size))] = std::move(value);
            } else {
                return false;
            }
            lua_pop(&state, 1);  // The next iteration retains only the original key.
        }
    };
    if (lua_istable(&state, nilsIndex)) {
        auto visited = visit(nilsIndex, true);
        if (!visited)
            return std::unexpected(std::move(visited.error()));
        if (!*visited)
            return std::monostate();
    }
    auto visited = visit(index, false);
    if (!visited)
        return std::unexpected(std::move(visited.error()));
    if (!*visited)
        return std::monostate();
    if (!ordered) {
        std::sort(intEntries.begin(), intEntries.end(), [](Entry const& a, Entry const& b) {
            return a.index < b.index || (a.index == b.index && a.order < b.order);
        });
        std::size_t count = 0;
        for (std::size_t i = 0; i < intEntries.size(); ++i) {
            if (count && intEntries[count - 1].index == intEntries[i].index)
                intEntries[count - 1].value = std::move(intEntries[i].value);
            else {
                if (count != i)
                    intEntries[count] = std::move(intEntries[i]);
                ++count;
            }
        }
        intEntries.resize(count);
    }
    bool interpretAsList =
        stringEntries.empty() && (typeHint == 1 || (typeHint != 2 && !intEntries.empty() &&
                                                    intEntries.back().index == intEntries.size()));
    if (interpretAsList) {
        if (!intEntries.empty() && intEntries.front().index == 0)
            return std::unexpected(LuaException("JSON array index must be positive"));
        JsonArray list(intEntries.empty() ? 0 : intEntries.back().index);
        for (auto& entry : intEntries)
            list[entry.index - 1] = std::move(entry.value);
        return std::expected<JsonTable, StarException>(std::in_place, std::move(list));
    }
    for (auto& entry : intEntries)
        stringEntries[Star::to_string(entry.index)] = std::move(entry.value);
    return std::expected<JsonTable, StarException>(std::in_place, std::move(stringEntries));
}

Json lua_detail::jarray_create() {
    return JsonArray();
}

Json lua_detail::jobject_create() {
    return JsonObject();
}

std::expected<LuaTable, StarException> lua_detail::jarray(LuaEngine& engine,
                                                          std::optional<LuaTable> table) {
    if (table) {
        auto inserted = insert_json_metatable(engine, *table, Json::Type::Array);
        if (!inserted)
            return std::unexpected(std::move(inserted.error()));
        return std::move(*table);
    }
    return json_container_to_table(engine, JsonArray());
}

std::expected<LuaTable, StarException> lua_detail::jobject(LuaEngine& engine,
                                                           std::optional<LuaTable> table) {
    if (table) {
        auto inserted = insert_json_metatable(engine, *table, Json::Type::Object);
        if (!inserted)
            return std::unexpected(std::move(inserted.error()));
        return std::move(*table);
    }
    return json_container_to_table(engine, JsonObject());
}

std::expected<void, StarException> lua_detail::jcont_remove(LuaTable const& table,
                                                            LuaValue const& key) {
    auto mt = table.get_metatable();
    if (!mt)
        return std::unexpected(std::move(mt.error()));
    if (*mt) {
        auto nils = (*mt)->raw_get<std::optional<LuaTable>>("__nils");
        if (!nils)
            return std::unexpected(std::move(nils.error()));
        if (*nils) {
            auto removed = (**nils).raw_set(key, LUA_NIL);
            if (!removed)
                return std::unexpected(std::move(removed.error()));
        }
    }
    return table.raw_set(key, LUA_NIL);
}

std::expected<std::size_t, StarException> lua_detail::jcont_size(LuaTable const& table) {
    std::size_t elemCount = 0;
    std::size_t highestIndex = 0;
    bool hintList = false;
    auto count = [&](LuaStackValue const& key, LuaStackValue const&) {
        ++elemCount;
        if (!hintList)
            return;
        auto i = stack_as_integer(key);
        if (i && *i >= 0)
            highestIndex = std::max<std::size_t>(*i, highestIndex);
        else
            hintList = false;
    };
    auto mt = table.get_metatable();
    if (!mt)
        return std::unexpected(std::move(mt.error()));
    if (*mt) {
        auto hint = (*mt)->raw_get<std::optional<int>>("__typehint");
        if (!hint)
            return std::unexpected(std::move(hint.error()));
        hintList = *hint == 1;
        auto nils = (*mt)->raw_get<std::optional<LuaTable>>("__nils");
        if (!nils)
            return std::unexpected(std::move(nils.error()));
        if (*nils) {
            auto counted = (**nils).iterate(count);
            if (!counted)
                return std::unexpected(std::move(counted.error()));
        }
    }
    auto counted = table.iterate(count);
    if (!counted)
        return std::unexpected(std::move(counted.error()));
    return hintList ? highestIndex : elemCount;
}

std::expected<void, StarException> lua_detail::jcont_resize(LuaTable const& table,
                                                            std::size_t targetSize) {
    auto trim = [targetSize](LuaTable const& entries) {
        return entries.iterate([&](LuaStackValue const& key,
                                   LuaStackValue const&) -> std::expected<void, StarException> {
            auto i = stack_as_integer(key);
            if (i && *i > 0 && static_cast<std::size_t>(*i) > targetSize)
                return entries.raw_set(key, LUA_NIL);
            return {};
        });
    };
    auto mt = table.get_metatable();
    if (!mt)
        return std::unexpected(std::move(mt.error()));
    if (*mt) {
        auto nils = (*mt)->raw_get<std::optional<LuaTable>>("__nils");
        if (!nils)
            return std::unexpected(std::move(nils.error()));
        if (*nils) {
            auto resized = trim(**nils);
            if (!resized)
                return std::unexpected(std::move(resized.error()));
        }
    }
    auto resized = trim(table);
    if (!resized)
        return std::unexpected(std::move(resized.error()));
    auto last = table.get(targetSize);
    if (!last)
        return std::unexpected(std::move(last.error()));
    return table.set(targetSize, std::move(*last));
}

std::optional<LuaInt> lua_detail::as_integer(LuaValue const& v) {
    if (std::holds_alternative<LuaInt>(v))
        return std::get<LuaInt>(v);
    if (std::holds_alternative<LuaFloat>(v))
        return exact_float_as_integer(std::get<LuaFloat>(v));
    return {};
}

}  // namespace Star
