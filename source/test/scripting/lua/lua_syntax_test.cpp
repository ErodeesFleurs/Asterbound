import std;

#include "gtest/gtest.h"

extern "C" {
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
}

TEST(LuaSyntaxTest, CompoundAssignmentOperators) {
    std::unique_ptr<lua_State, decltype(&lua_close)> state(luaL_newstate(), &lua_close);
    ASSERT_NE(state.get(), nullptr);
    luaL_openlibs(state.get());
    EXPECT_EQ(luaL_dostring(state.get(), R"LUA(
    local x = 10
    x += 2 * 3; assert(x == 16)
    x -= 3; assert(x == 13)
    x *= 2; assert(x == 26)
    x %= 7; assert(x == 5)
    x /= 2; assert(x == 2.5)
    x = 17; x //= 3; assert(x == 5)
    x = "a"; x ..= "b" .. "c"; assert(x == "abc")
    x = 3; x <<= 2; assert(x == 12)
    x >>= 1; assert(x == 6)
    x &= 3; assert(x == 2)
    x |= 8; assert(x == 10)

    local function update()
      x += 1
    end
    update(); assert(x == 11)
    extensionValue = 2
    extensionValue *= 4
    assert(extensionValue == 8)
  )LUA"),
              LUA_OK)
        << lua_tostring(state.get(), -1);
}

TEST(LuaSyntaxTest, CompoundAssignmentEvaluatesLvalueOnce) {
    std::unique_ptr<lua_State, decltype(&lua_close)> state(luaL_newstate(), &lua_close);
    ASSERT_NE(state.get(), nullptr);
    luaL_openlibs(state.get());
    EXPECT_EQ(luaL_dostring(state.get(), R"LUA(
    local values = {20, field = 7}
    local tableCalls, keyCalls, rhsCalls = 0, 0, 0
    local function receiver()
      tableCalls = tableCalls + 1
      return values
    end
    local function key()
      keyCalls = keyCalls + 1
      return 1
    end
    local function rhs()
      rhsCalls = rhsCalls + 1
      return 3
    end
    receiver()[key()] += rhs()
    assert(values[1] == 23)
    assert(tableCalls == 1 and keyCalls == 1 and rhsCalls == 1)
    receiver().field *= rhs()
    assert(values.field == 21)
    assert(tableCalls == 2 and keyCalls == 1 and rhsCalls == 2)
    values[1] //= 2
    values.field -= 1
    assert(values[1] == 11 and values.field == 20)

    local gets, sets, adds = 0, 0, 0
    local number = setmetatable({}, {
      __add = function(left, right)
        adds = adds + 1
        assert(left ~= nil and right == 4)
        return 99
      end
    })
    local proxy = setmetatable({}, {
      __index = function(_, name)
        gets = gets + 1
        assert(name == "value")
        return number
      end,
      __newindex = function(_, name, value)
        sets = sets + 1
        assert(name == "value" and value == 99)
      end
    })
    proxy.value += 4
    assert(gets == 1 and sets == 1 and adds == 1)
  )LUA"),
              LUA_OK)
        << lua_tostring(state.get(), -1);
}

TEST(LuaSyntaxTest, LegacyControlWritesLeaveIteratorStateAlone) {
    std::unique_ptr<lua_State, decltype(&lua_close)> state(luaL_newstate(), &lua_close);
    ASSERT_NE(state.get(), nullptr);
    luaL_openlibs(state.get());
    EXPECT_EQ(luaL_dostring(state.get(), R"LUA(
    local sum = 0
    for i = 1, 3 do
      i += 1
      sum += i
      i = nil
    end
    assert(sum == 9)
    local samples = {}
    for y = 3.75, 1, -1 do
      assert(#samples < 3 and y == 3.75 - #samples)
      y = math.floor(y)
      samples[#samples+1] = y
    end
    assert(table.concat(samples) == "321")
    local count = 0
    for i = math.maxinteger - 1, math.maxinteger do
      assert(i == math.maxinteger - 1 + count)
      i, count = false, count + 1
    end
    assert(count == 2)
    local values, normalized = {Alpha = 4, Beta = 8}, {}
    for k, v in pairs(values) do
      k, v = k:lower(), v + 1
      assert(not normalized[k])
      normalized[k] = v
    end
    assert(normalized.alpha == 5 and normalized.beta == 9 and values.Alpha == 4)
    for key, value in next, values do
      key = key:lower()
      assert(normalized[key] == value + 1)
    end
    local calls, closed = 0, 0
    local function iterator(state, previous)
      assert(previous == calls and state == values)
      calls += 1
      if calls < 4 then return calls, calls * 10, calls * 100 end
    end
    local guard = setmetatable({}, {__close = function() closed += 1 end})
    for key, value, extra in iterator, values, 0, guard do
      assert(extra == key * 100 and value == key * 10)
      key = false
      if calls == 1 then goto continue end
      if calls == 3 then break end
      ::continue::
    end
    assert(calls == 3 and closed == 1)
  )LUA"),
              LUA_OK)
        << lua_tostring(state.get(), -1);
}

TEST(LuaSyntaxTest, LoopCopiesFollowLexicalScopeAndSurviveBytecode) {
    std::unique_ptr<lua_State, decltype(&lua_close)> state(luaL_newstate(), &lua_close);
    ASSERT_NE(state.get(), nullptr);
    luaL_openlibs(state.get());
    EXPECT_EQ(luaL_dostring(state.get(), R"LUA(
    local function make()
      local getters, setters = {}, {}
      for k, v in ipairs({10, 20, 30}) do
        assert(k == #getters + 1)
        getters[k] = function() return k end
        local function setter()
          return function(value) k = value end
        end
        setters[k] = setter()
        if k ~= 2 then setters[k](v) end
        for k = 1, 2 do k = false end
        for k, k in ipairs({42}) do assert(k == 42) end
      end
      return getters, setters
    end
    local getters, setters = assert(load(string.dump(make)))()
    assert(getters[1]() == 10 and getters[2]() == 2 and getters[3]() == 30)
    setters[1](7)
    assert(getters[1]() == 7 and getters[3]() == 30)

    -- Only the loop that actually needs a copy can spend another local.
    local names = {}
    for i = 1, 197 do names[i] = "x"..i end
    local chunk = assert(load("for i=1,1 do i=nil end; local " ..
      table.concat(names, ",") .. "; for i=1,1 do return i end"))
    assert(chunk() == 1)
    assert(not load("for i=1,2 do i=0; local i <const> = {}; i=0 end"))
    assert(not load("local i <const> = {}; for j=1,2 do j=0; local function f() i=0 end end"))
    assert(not load("for i=1,2 do i=0; local x <close> = nil; x=nil end"))
    assert(not load("for i=1,2 do i=0 end; global x <const> = 3; x += 1"))
    local bad, err = load("for i=1,2 do i=0 end\nlocal = 3", "@bad.lua")
    assert(not bad and err:find("bad.lua:2:", 1, true))
  )LUA"),
              LUA_OK)
        << lua_tostring(state.get(), -1);
}

TEST(LuaSyntaxTest, GlobalNamesCoexistWithDeclarationsAndLoopCopies) {
    std::unique_ptr<lua_State, decltype(&lua_close)> state(luaL_newstate(), &lua_close);
    ASSERT_NE(state.get(), nullptr);
    luaL_openlibs(state.get());
    EXPECT_EQ(luaL_dostring(state.get(), R"LUA(
    global = 3
    global += 1
    assert(_ENV["global"] == 4)
    global assert, ipairs
    global scale <const> = 2
    global function scaled(global)
      return global * scale
    end
    local save = {global = {10, 20}}
    do
      local global = save.global
      global[1], global[2] = global[2], global[1]
      for global, value in ipairs(global) do
        global -= 1
        assert(scaled(value) == 40 - global * 20)
      end
    end
    global *
    save.global[1] += global
    assert(save["global"][1] == 24 and save.global[2] == 10)
  )LUA"),
              LUA_OK)
        << lua_tostring(state.get(), -1);
    EXPECT_EQ(luaL_loadstring(state.get(), "global global <const> = 1; global += 1"),
              LUA_ERRSYNTAX);
}

TEST(LuaSyntaxTest, CompoundAssignmentHonorsConstDeclarations) {
    std::unique_ptr<lua_State, decltype(&lua_close)> state(luaL_newstate(), &lua_close);
    ASSERT_NE(state.get(), nullptr);
    EXPECT_EQ(luaL_loadstring(state.get(), "local value <const> = 3; value += 1"), LUA_ERRSYNTAX);
    lua_settop(state.get(), 0);
    EXPECT_EQ(luaL_loadstring(state.get(), "global value <const> = 3; value += 1"), LUA_ERRSYNTAX);
    lua_settop(state.get(), 0);
    EXPECT_EQ(luaL_loadstring(state.get(), "local value <const> = {}; value = {}"), LUA_ERRSYNTAX);
    lua_settop(state.get(), 0);
    EXPECT_EQ(luaL_loadstring(state.get(), "global value <const> = {}; value = {}"), LUA_ERRSYNTAX);
    lua_settop(state.get(), 0);
    EXPECT_EQ(luaL_loadstring(state.get(),
                              "local value <const> = 3; for i = 1, 2 do value = i end"),
              LUA_ERRSYNTAX);
    lua_settop(state.get(), 0);
    EXPECT_EQ(luaL_loadstring(state.get(),
                              "global value <const> = 3; for i in pairs({}) do value += i end"),
              LUA_ERRSYNTAX);
    lua_settop(state.get(), 0);
    EXPECT_EQ(luaL_loadstring(state.get(), "local value = {}; value?.field += 1"), LUA_ERRSYNTAX);
}

TEST(LuaSyntaxTest, SafeNavigationShortCircuitsAndPreservesValues) {
    std::unique_ptr<lua_State, decltype(&lua_close)> state(luaL_newstate(), &lua_close);
    ASSERT_NE(state.get(), nullptr);
    luaL_openlibs(state.get());
    EXPECT_EQ(luaL_dostring(state.get(), R"LUA(
    local absent, disabled = nil, false
    local receiverCalls, keyCalls, indexCalls = 0, 0, 0
    local function key()
      keyCalls = keyCalls + 1
      return "child"
    end
    local function receiver(value)
      receiverCalls = receiverCalls + 1
      return value
    end
    assert(absent?.child == nil)
    assert(disabled?.child == false)
    assert(absent?[key()] == nil)
    assert(disabled?[key()] == false)
    assert(keyCalls == 0)
    assert(receiver(nil)?[key()] == nil)
    assert(receiverCalls == 1 and keyCalls == 0)

    local value = {child = {answer = 42}}
    assert(receiver(value)?[key()]?.answer == 42)
    assert(receiverCalls == 2 and keyCalls == 1)
    assert(value?.missing?.answer == nil)
    assert((absent?.child or value)?.child?.answer == 42)
    assert(value?.child?.answer + 1 == 43)
    local proxy = setmetatable({}, {
      __index = function(_, name)
        indexCalls = indexCalls + 1
        assert(name == "child")
        return value.child
      end
    })
    assert(proxy?.child?.answer == 42)
    assert(indexCalls == 1)
    local a, b, c = 7, absent?[key()], value?.child?.answer
    assert(a == 7 and b == nil and c == 42 and keyCalls == 1)
    local function checkArguments(a, b, c)
      assert(a == 1 and b == nil and c == 42)
    end
    checkArguments(1, absent?.child, value?.child?.answer)
  )LUA"),
              LUA_OK)
        << lua_tostring(state.get(), -1);
}

TEST(LuaSyntaxTest, MathExtensionsPreserveNumericSemantics) {
    std::unique_ptr<lua_State, decltype(&lua_close)> state(luaL_newstate(), &lua_close);
    ASSERT_NE(state.get(), nullptr);
    luaL_openlibs(state.get());
    EXPECT_EQ(luaL_dostring(state.get(), R"LUA(
    assert(math.round(1.5) == 2 and math.round(-1.5) == -2)
    assert(math.type(math.round(1.5)) == "integer")
    assert(math.round(math.maxinteger) == math.maxinteger)
    assert(math.round(math.mininteger) == math.mininteger)
    assert(math.round(math.huge) == math.huge)
    assert(math.copysign(-3) == 3)
    assert(math.copysign(3, -1) == -3)
    assert(1 / math.copysign(0, -1) == -math.huge)
  )LUA"),
              LUA_OK)
        << lua_tostring(state.get(), -1);
}
