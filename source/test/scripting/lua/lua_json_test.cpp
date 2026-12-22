import std;
import star.format;
import star.lua;
import star.lua_converters;
import star.string;
import star.string_view;
import star.json;

#include "gtest/gtest.h"

using namespace Star;

TEST(LuaJsonTest, Scope) {
    auto engineResult = LuaEngine::create();
    ASSERT_TRUE(engineResult);
    auto& engine = *engineResult;
    auto script1Result = engine->compile(
        R"SCRIPT(
        function increment()
          self.called = self.called + 1
          return self.called
        end
      )SCRIPT");
    ASSERT_TRUE(script1Result);
    auto script1 = std::move(*script1Result);

    auto script2Result = engine->compile(
        R"SCRIPT(
        scopeValue = 42

        function increment()
          self.called = self.called + 1
          return self.called
        end
      )SCRIPT");
    ASSERT_TRUE(script2Result);
    auto script2 = std::move(*script2Result);

    auto context1Result = engine->create_context();
    ASSERT_TRUE(context1Result);
    auto context1 = std::move(*context1Result);
    auto context2Result = engine->create_context();
    ASSERT_TRUE(context2Result);
    auto context2 = std::move(*context2Result);

    ASSERT_TRUE((context1.load(script1)));
    ASSERT_TRUE((context2.load(script2)));

    ASSERT_TRUE((context1.set_path("self", JsonObject{{"called", 0}})));
    ASSERT_TRUE((context2.set_path("self", JsonObject{{"called", 0}})));

    EXPECT_EQ(context1.contains("self"), true);
    EXPECT_EQ(context1.contains("increment"), true);

    EXPECT_EQ(context1.invoke_path<Json>("increment"), 1);
    EXPECT_EQ(context1.invoke_path<Json>("increment"), 2);
    EXPECT_EQ(context1.invoke_path<Json>("increment"), 3);
    EXPECT_EQ(context2.invoke_path<Json>("increment"), 1);
    EXPECT_EQ(context1.invoke_path<Json>("increment"), 4);
    EXPECT_EQ(context2.invoke_path<Json>("increment"), 2);

    auto context3Result = engine->create_context();
    ASSERT_TRUE(context3Result);
    auto context3 = std::move(*context3Result);
    ASSERT_TRUE((context3.load(script2)));
    ASSERT_TRUE((context3.set_path("self", JsonObject{{"called", 0}})));

    EXPECT_EQ(context2.invoke_path<Json>("increment"), 3);
    EXPECT_EQ(context3.invoke_path<Json>("increment"), 1);
    EXPECT_EQ(context1.invoke_path<Json>("increment"), 5);

    EXPECT_EQ(context1.contains("scopeValue"), false);
    EXPECT_EQ(context3.contains("scopeValue"), true);
}

TEST(LuaJsonTest, FunkyRecursion) {
    auto engineResult = LuaEngine::create();
    ASSERT_TRUE(engineResult);
    auto& engine = *engineResult;

    auto context1Result = engine->create_context();
    ASSERT_TRUE(context1Result);
    auto context1 = std::move(*context1Result);
    ASSERT_TRUE((context1.load(
        R"SCRIPT(
        mine = 1

        function util()
          mine = 1
          return mine
        end

        function util3()
          mine = 1
          return callbacks.util2()
        end
      )SCRIPT")));

    auto context2Result = engine->create_context();
    ASSERT_TRUE(context2Result);
    auto context2 = std::move(*context2Result);
    ASSERT_TRUE((context2.load(
        R"SCRIPT(
        mine = 2

        function util2()
          return 4
        end

        function entry()
          local other = callbacks.util()
          return {other, mine}
        end

        function entry2()
          local other = callbacks.util2()
          return {other, mine}
        end

        function entry3()
          local other = callbacks.util3()
          return {other, mine}
        end
      )SCRIPT")));

    LuaCallbacks callbacks;
    ASSERT_TRUE(
        (callbacks.register_callback("util", [&context1]() -> std::expected<Json, StarException> {
            return context1.invoke_path<Json>("util");
        })));
    ASSERT_TRUE(
        (callbacks.register_callback("util2", [&context2]() -> std::expected<Json, StarException> {
            return context2.invoke_path<Json>("util2");
        })));
    ASSERT_TRUE(
        (callbacks.register_callback("util3", [&context1]() -> std::expected<Json, StarException> {
            return context1.invoke_path<Json>("util3");
        })));

    ASSERT_TRUE((context1.set_callbacks("callbacks", callbacks)));
    ASSERT_TRUE((context2.set_callbacks("callbacks", callbacks)));

    auto resResult = context2.invoke_path<Json>("entry");
    ASSERT_TRUE(resResult);
    auto res = std::move(*resResult);
    EXPECT_EQ(res.get(0), 1);
    EXPECT_EQ(res.get(1), 2);

    auto res2Result = context2.invoke_path<Json>("entry2");
    ASSERT_TRUE(res2Result);
    auto res2 = std::move(*res2Result);
    EXPECT_EQ(res2.get(0), 4);
    EXPECT_EQ(res2.get(1), 2);

    auto res3Result = context2.invoke_path<Json>("entry3");
    ASSERT_TRUE(res3Result);
    auto res3 = std::move(*res3Result);
    EXPECT_EQ(res3.get(0), 4);
    EXPECT_EQ(res3.get(1), 2);
}

TEST(LuaJsonTest, TypeConversion) {
    auto engineResult = LuaEngine::create();
    ASSERT_TRUE(engineResult);
    auto& engine = *engineResult;
    auto contextResult = engine->create_context();
    ASSERT_TRUE(contextResult);
    auto context = std::move(*contextResult);
    ASSERT_TRUE((context.load(
        R"SCRIPT(
        var1 = "1"
        var2 = {}
        array = {{name = "nested"}, 7}
        object = {values = {3, 4}, flag = false}
      )SCRIPT")));

    EXPECT_EQ(context.get_path<String>("var1"), "1");
    EXPECT_EQ(context.get_path<double>("var1"), 1.0);
    for (auto const& [path, expected] :
         {std::pair{"var2", JsonArray{}},
          std::pair{"array", JsonArray{JsonObject{{"name", "nested"}}, 7}}})
        EXPECT_EQ(context.get_path<JsonArray>(path), expected);
    for (auto const& [path, expected] :
         {std::pair{"var2", JsonObject{}},
          std::pair{"object", JsonObject{{"values", JsonArray{3, 4}}, {"flag", false}}}})
        EXPECT_EQ(context.get_path<JsonObject>(path), expected);
    EXPECT_EQ(context.eval<JsonObject>("jarray()"), JsonObject());
    EXPECT_EQ(context.eval<JsonArray>("jobject()"), JsonArray());
    EXPECT_FALSE(context.eval<JsonObject>("{1}"));
    EXPECT_FALSE(context.eval<JsonArray>("{key = 1}"));
}

TEST(LuaJsonTest, ChunkBoundaries) {
    auto engineResult = LuaEngine::create();
    ASSERT_TRUE(engineResult);
    auto& engine = *engineResult;
    auto contextResult = engine->create_context();
    ASSERT_TRUE(contextResult);
    auto context = std::move(*contextResult);

    ASSERT_TRUE((context.load(
        R"SCRIPT(
        function func()
          return env.thing()
        end
      )SCRIPT")));

    ASSERT_TRUE((context.load(
        R"SCRIPT(
        env = {}

        function env.thing()
          local temp = {
            foo = extern.var
          }

          return temp.foo
        end
      )SCRIPT")));

    ASSERT_TRUE((context.set_path("extern", JsonObject{{"var", 1}})));

    EXPECT_EQ(context.invoke_path<int>("func"), 1);
}

TEST(LuaJsonTest, CustomObjectType) {
    auto engineResult = LuaEngine::create();
    ASSERT_TRUE(engineResult);
    auto& engine = *engineResult;
    auto contextResult = engine->create_context();
    ASSERT_TRUE(contextResult);
    auto context = std::move(*contextResult);

    ASSERT_TRUE((context.load(
        R"SCRIPT(
        function createObject()
          map = jobject()
          map.foo = 'hello'
          map.bar = nil
          map.baz = nil
          return map
        end

        function handleObject(arg)
          arg.bar = 'noodles'
          arg.test1 = jarray()
          arg.test2 = jobject()
          return arg
        end

        function iteratePairs()
          local map = jobject()
          map.foo = 1
          map.foo = nil
          map.bar = 1

          local keys = {}
          for key, val in pairs(map) do
            table.insert(keys, key)
          end
          return keys
        end

        function nilsRemoved()
          local map = jobject()
          map.foo = 1
          map.foo = nil
          return rawget(map, "foo")
        end

        function removeObject(arg, key)
          jremove(arg, key)
          return arg
        end
      )SCRIPT")));

    auto testResult = context.invoke_path<JsonObject>("createObject");
    ASSERT_TRUE(testResult);
    auto test = std::move(*testResult);
    JsonObject comp = {{"foo", "hello"}, {"bar", Json()}, {"baz", Json()}};
    EXPECT_EQ(test, comp);

    auto updatedTest =
        context.invoke_path<JsonObject>("handleObject", JsonObject{{"foo", JsonArray()},
                                                                   {"bar", Json()},
                                                                   {"baz", "hunky dory"},
                                                                   {"baf", Json()}});
    ASSERT_TRUE(updatedTest);
    test = std::move(*updatedTest);
    comp = {{"foo", JsonArray()}, {"bar", "noodles"},     {"baz", "hunky dory"},
            {"baf", Json()},      {"test1", JsonArray()}, {"test2", JsonObject()}};
    EXPECT_EQ(test, comp);

    auto testArrayResult = context.invoke_path<JsonArray>("iteratePairs");
    ASSERT_TRUE(testArrayResult);
    auto testArray = std::move(*testArrayResult);
    JsonArray compArray = {"bar"};
    EXPECT_EQ(testArray, compArray);

    auto testValueResult = context.invoke_path<Json>("nilsRemoved");
    ASSERT_TRUE(testValueResult);
    auto testValue = std::move(*testValueResult);
    EXPECT_EQ(testValue, Json());

    auto testValue2Result =
        context.invoke_path<Json>("removeObject",
                                  JsonObject{{"foo", 1}, {"bar", Json()}, {"baz", Json()}}, "bar");
    ASSERT_TRUE(testValue2Result);
    auto testValue2 = std::move(*testValue2Result);
    Json compValue2 = JsonObject{{"foo", 1}, {"baz", Json()}};
    EXPECT_EQ(testValue2, compValue2);
}

TEST(LuaJsonTest, CustomArrayType) {
    auto engineResult = LuaEngine::create();
    ASSERT_TRUE(engineResult);
    auto& engine = *engineResult;
    auto contextResult = engine->create_context();
    ASSERT_TRUE(contextResult);
    auto context = std::move(*contextResult);

    ASSERT_TRUE((context.load(
        R"SCRIPT(
        function createArray()
          list = jarray()
          list[1] = 1
          list[2] = 1
          list[3] = 1
          list[7] = 1
          list[12] = nil
          return list
        end

        function handleArray(arg)
          arg[1] = 'noodles'
          arg[4] = jarray()
          arg[9] = jobject()
          arg[10] = nil
          return arg
        end

        function iteratePairs()
          local list = jarray()
          list[1] = 1
          list[5] = nil
          list[4] = 1
          list[9] = nil

          local keys = {}
          for key, val in pairs(list) do
            table.insert(keys, key)
          end
          return keys
        end

        function resizeArray(arg, size)
          jresize(arg, size)
          return arg
        end

        function listSize(list)
          return jsize(list)
        end

        function listSize2()
          return jsize({1, 1, 1, 1, 1})
        end
      )SCRIPT")));

    auto testResult = context.invoke_path<JsonArray>("createArray");
    ASSERT_TRUE(testResult);
    auto test = std::move(*testResult);
    JsonArray comp = {
        1, 1, 1, {}, {}, {}, 1, {}, {}, {}, {}, {},
    };
    EXPECT_EQ(test, comp);

    auto updatedTest = context.invoke_path<JsonArray>("handleArray", JsonArray{
                                                                         2,
                                                                         {},
                                                                         5,
                                                                         6,
                                                                         {},
                                                                         {},
                                                                         "omg",
                                                                     });
    ASSERT_TRUE(updatedTest);
    test = std::move(*updatedTest);
    comp = {
        "noodles", {}, 5, JsonArray{}, {}, {}, "omg", {}, JsonObject{}, {},
    };
    EXPECT_EQ(test, comp);

    auto testArrayResult = context.invoke_path<JsonArray>("iteratePairs");
    ASSERT_TRUE(testArrayResult);
    auto testArray = std::move(*testArrayResult);
    JsonArray compArray = {1, 4};
    EXPECT_EQ(testArray, compArray);

    auto testArray2Result =
        context.invoke_path<JsonArray>("resizeArray", JsonArray{1, 2, 3, 4, 5, Json(), Json(), 8},
                                       4);
    ASSERT_TRUE(testArray2Result);
    auto testArray2 = std::move(*testArray2Result);
    JsonArray compArray2 = {1, 2, 3, 4};
    EXPECT_EQ(testArray2, compArray2);

    auto testArray3Result = context.invoke_path<JsonArray>("resizeArray", JsonArray{1, 2, 3, 4}, 6);
    ASSERT_TRUE(testArray3Result);
    auto testArray3 = std::move(*testArray3Result);
    JsonArray compArray3 = {1, 2, 3, 4, Json(), Json()};
    EXPECT_EQ(testArray3, compArray3);

    auto test4Result =
        context.invoke_path<Json>("listSize", JsonArray{1, 2, 3, 4, Json(), Json(), Json()});
    ASSERT_TRUE(test4Result);
    auto test4 = std::move(*test4Result);
    EXPECT_EQ(test4, 7);

    EXPECT_EQ(context.invoke_path<Json>("listSize2"), Json(5));
}

TEST(LuaJsonTest, ContainerScansUseStrictNumericIndices) {
    auto engine = LuaEngine::create();
    ASSERT_TRUE(engine);
    auto context = (*engine)->create_context();
    ASSERT_TRUE(context);
    auto checked = context->eval<bool>(R"LUA(
    local sparse = jarray{[0] = "zero", [8.0] = {}}
    assert(jsize(sparse) == 8)
    sparse[13] = nil
    sparse[17] = nil
    assert(jsize(sparse) == 17)
    jresize(sparse, 10)
    assert(jsize(sparse) == 10)
    local nils = getmetatable(sparse).__nils
    assert(rawget(nils, 10) ~= nil and rawget(nils, 13) == nil and rawget(nils, 17) == nil)
    assert(jsize(jarray{[math.maxinteger] = {}}) == math.maxinteger)

    local marker = function() end
    local mixed = jarray{[8.0] = {}, [math.maxinteger] = marker}
    local mixedNils = getmetatable(mixed).__nils
    mixed[15] = nil
    mixed[19] = nil
    local nonIndices = {"20", -1, math.mininteger, 1.25, 0x1p63, math.huge, -math.huge, marker}
    for _, key in ipairs(nonIndices) do
      local actual = jarray{[11] = true, [key] = marker}
      assert(jsize(actual) == 2)
      local tracked = jarray{[11] = true}
      tracked[key] = nil
      assert(jsize(tracked) == 2)
      rawset(mixed, key, marker)
      rawset(mixedNils, key, 0)
    end
    assert(jsize(mixed) == 2 * #nonIndices + 4)
    jresize(mixed, 3)
    assert(rawget(mixed, 8) == nil and rawget(mixed, math.maxinteger) == nil)
    assert(rawget(mixedNils, 15) == nil and rawget(mixedNils, 19) == nil and rawget(mixedNils, 3) ~= nil)
    for _, key in ipairs(nonIndices) do
      assert(rawget(mixed, key) == marker and rawget(mixedNils, key) == 0)
    end
    return true
  )LUA");
    ASSERT_TRUE(checked) << checked.error().what();
    EXPECT_TRUE(*checked);
}

TEST(LuaJsonTest, ContainerResizeKeepsFinalMetamethods) {
    auto engine = LuaEngine::create();
    ASSERT_TRUE(engine);
    auto context = (*engine)->create_context();
    ASSERT_TRUE(context);
    auto checked = context->eval<bool>(R"LUA(
    local value = {}
    for _, failure in ipairs{"none", "get", "set"} do
      local events = ""
      local values = setmetatable({[17] = true}, {
        __pairs = function() error("scan must not use pairs") end,
        __index = function(t, key)
          assert(key == 3 and rawget(t, 17) == nil)
          events = events .. "get"
          if failure == "get" then error("get failed") end
          return value
        end,
        __newindex = function(t, key, last)
          assert(key == 3 and last == value)
          events = events .. "set"
          if failure == "set" then error("set failed") end
          rawset(t, key, last)
        end
      })
      assert(jsize(values) == 1)
      local ok, err = pcall(jresize, values, 3)
      assert(events == (failure == "get" and "get" or "getset"))
      if failure == "none" then
        assert(ok and rawget(values, 3) == value)
      else
        assert(not ok and tostring(err):find(failure .. " failed", 1, true))
      end
    end
    return true
  )LUA");
    ASSERT_TRUE(checked) << checked.error().what();
    EXPECT_TRUE(*checked);
}

TEST(LuaJsonTest, ContainerScansValidateIgnoredKeysAndValues) {
    auto engine = LuaEngine::create(false);
    ASSERT_TRUE(engine);
    auto context = (*engine)->create_context();
    ASSERT_TRUE(context);
    auto checked = context->eval<bool>(R"LUA(
    local captured = {}
    local function holder() return captured end
    local token = debug.upvalueid(holder, 1)
    local function unsupported(call, ...)
      local ok, err = pcall(call, ...)
      assert(not ok and tostring(err):find("Unsupported type in popLuaValue", 1, true))
    end
    for _, entries in ipairs{{[token] = {}}, {[30] = token}} do
      unsupported(jsize, entries)
      unsupported(jresize, entries, 3)
      local tracked = setmetatable({}, {__nils = entries, __typehint = 1})
      unsupported(jsize, tracked)
      unsupported(jresize, tracked, 3)
    end

    local malformed = setmetatable({}, {__nils = false})
    assert(not pcall(jsize, malformed))
    assert(not pcall(jresize, malformed, 3))
    local final = setmetatable({}, {
      __index = function() return token end,
      __newindex = function() error("invalid final value reached set") end
    })
    unsupported(jresize, final, 3)
    assert(jsize(jarray{[5] = {}}) == 5)
    return true
  )LUA");
    ASSERT_TRUE(checked) << checked.error().what();
    EXPECT_TRUE(*checked);
}

TEST(LuaJsonTest, CustomArrayType2) {
    auto engineResult = LuaEngine::create();
    ASSERT_TRUE(engineResult);
    auto& engine = *engineResult;
    auto contextResult = engine->create_context();
    ASSERT_TRUE(contextResult);
    auto context = std::move(*contextResult);

    ASSERT_TRUE((context.load(
        R"SCRIPT(
        function doTest()
          sampleTable = jobject()
          sampleTable[18] = 0
          sampleTable[37] = 0

          targetTable = jobject()

          for k, v in pairs(sampleTable) do
            targetTable[k] = v
          end

          return targetTable
        end

        function arrayLogic1()
          l = {}
          l[1] = "foo"
          l[2] = "bar"
          return l
        end

        function arrayLogic2()
          l = {}
          l[1] = "foo"
          l[2.1] = "bar"
          return l
        end

        function arrayLogic3()
          l = jarray()
          l[1] = "foo"
          l[2] = "bar"
          return l
        end
      )SCRIPT")));

    auto testResult = context.invoke_path<JsonObject>("doTest");
    ASSERT_TRUE(testResult);
    auto test = std::move(*testResult);
    JsonObject comp = {{"18", 0}, {"37", 0}};
    EXPECT_EQ(test, comp);

    auto arrayTest1Result = context.invoke_path<Json>("arrayLogic1");
    ASSERT_TRUE(arrayTest1Result);
    auto arrayTest1 = std::move(*arrayTest1Result);
    Json arrayComp1 = JsonArray{"foo", "bar"};
    EXPECT_EQ(arrayTest1, arrayComp1);

    auto arrayTest2Result = context.invoke_path<Json>("arrayLogic2");
    ASSERT_TRUE(arrayTest2Result);
    auto arrayTest2 = std::move(*arrayTest2Result);
    Json arrayComp2 = JsonObject{{"1", "foo"}, {"2.1", "bar"}};
    EXPECT_EQ(arrayTest2, arrayComp2);

    auto arrayTest3Result = context.invoke_path<Json>("arrayLogic3");
    ASSERT_TRUE(arrayTest3Result);
    auto arrayTest3 = std::move(*arrayTest3Result);
    Json arrayComp3 = JsonArray{"foo", "bar"};
    EXPECT_EQ(arrayTest3, arrayComp3);
}

TEST(LuaJsonTest, IntFloat) {
    auto engineResult = LuaEngine::create();
    ASSERT_TRUE(engineResult);
    auto& engine = *engineResult;
    auto contextResult = engine->create_context();
    ASSERT_TRUE(contextResult);
    auto context = std::move(*contextResult);

    ASSERT_TRUE((context.load(
        R"SCRIPT(
        function returnFloat()
          return 1.0
        end

        function returnInt()
          return 1
        end

        function printNumber(n)
          return tostring(n)
        end
      )SCRIPT")));

    auto floatResult = context.invoke_path<Json>("returnFloat");
    ASSERT_TRUE(floatResult);
    EXPECT_TRUE(floatResult->is_type(Json::Type::Float));
    auto intResult = context.invoke_path<Json>("returnInt");
    ASSERT_TRUE(intResult);
    EXPECT_TRUE(intResult->is_type(Json::Type::Int));
    EXPECT_EQ(context.invoke_path<String>("printNumber", 1.0), "1.0");
    EXPECT_EQ(context.invoke_path<String>("printNumber", 1), "1");
}

TEST(LuaJsonTest, MixedKeysPreserveNestedJsonKinds) {
    auto engine = LuaEngine::create();
    ASSERT_TRUE(engine);
    auto context = (*engine)->create_context();
    ASSERT_TRUE(context);
    ASSERT_TRUE(context->load(R"SCRIPT(
    function mixedKeys()
      local result = jobject()
      result[1] = jarray()
      result[2.5] = jobject()
      result.named = nil
      result.nested = {jarray(), jobject()}
      return result
    end
  )SCRIPT"));
    auto result = context->invoke_path<Json>("mixedKeys");
    ASSERT_TRUE(result);
    Json expected = JsonObject{{"1", JsonArray{}},
                               {"2.5", JsonObject{}},
                               {"named", Json()},
                               {"nested", JsonArray{JsonArray{}, JsonObject{}}}};
    EXPECT_EQ(*result, expected);
}

TEST(LuaJsonTest, ActualValuesOverrideNullTracking) {
    auto engine = LuaEngine::create();
    ASSERT_TRUE(engine);
    auto context = (*engine)->create_context();
    ASSERT_TRUE(context);
    ASSERT_TRUE(context->load(R"SCRIPT(
    function overwrittenNulls()
      local object = jobject()
      object.value = nil
      rawset(object, "value", 42)
      local array = jarray()
      array[1] = nil
      rawset(array, 1, 7)
      return {object, array}
    end
  )SCRIPT"));
    auto result = context->invoke_path<Json>("overwrittenNulls");
    ASSERT_TRUE(result);
    Json expected = JsonArray{JsonObject{{"value", 42}}, JsonArray{7}};
    EXPECT_EQ(*result, expected);
}

TEST(LuaJsonTest, InvalidArrayIndexDoesNotPoisonContext) {
    auto engine = LuaEngine::create();
    ASSERT_TRUE(engine);
    auto context = (*engine)->create_context();
    ASSERT_TRUE(context);
    ASSERT_TRUE(context->load(R"SCRIPT(
    function invalidArray()
      local array = jarray()
      array[0] = 42
      return array
    end
    function validArray()
      return {42}
    end
  )SCRIPT"));
    auto invalid = context->invoke_path<Json>("invalidArray");
    EXPECT_FALSE(invalid);
    auto valid = context->invoke_path<Json>("validArray");
    ASSERT_TRUE(valid);
    EXPECT_EQ(*valid, Json(JsonArray{42}));
}

TEST(LuaJsonTest, UnsupportedFunctionsAreConversionMisses) {
    auto engine = LuaEngine::create();
    ASSERT_TRUE(engine);
    auto context = (*engine)->create_context();
    ASSERT_TRUE(context);
    ASSERT_TRUE(context->load(R"SCRIPT(
    function unsupportedValue()
      return {value = function() end}
    end
    function unsupportedKey()
      return {[function() end] = 42}
    end
  )SCRIPT"));
    for (std::string_view name : {"unsupportedValue", "unsupportedKey"}) {
        auto value = context->invoke_path<LuaValue>(name);
        ASSERT_TRUE(value);
        auto converted = (*engine)->lua_maybe_to<Json>(*value);
        ASSERT_TRUE(converted);
        EXPECT_FALSE(*converted);
        auto array = (*engine)->lua_maybe_to<JsonArray>(*value);
        ASSERT_TRUE(array);
        EXPECT_FALSE(*array);
        auto object = (*engine)->lua_maybe_to<JsonObject>(*value);
        ASSERT_TRUE(object);
        EXPECT_FALSE(*object);
    }
}

TEST(LuaJsonTest, UnsupportedNativeValuesRemainErrorsBeforeConversionMisses) {
    auto engine = LuaEngine::create(false);
    ASSERT_TRUE(engine);
    auto context = (*engine)->create_context();
    ASSERT_TRUE(context);
    ASSERT_TRUE(context->load(R"SCRIPT(
    local captured = {}
    local function holder() return captured end
    local token = debug.upvalueid(holder, 1)
    function invalidValue() return {value = token} end
    function invalidKey() return {[token] = function() end} end
    function invalidValueWithFunctionKey() return {[function() end] = token} end
    function invalidNullTracking()
      local result = jobject()
      getmetatable(result).__nils.ignored = token
      return result
    end
  )SCRIPT"));
    for (std::string_view name :
         {"invalidValue", "invalidKey", "invalidValueWithFunctionKey", "invalidNullTracking"}) {
        auto value = context->invoke_path<LuaValue>(name);
        ASSERT_TRUE(value);
        auto converted = (*engine)->lua_maybe_to<Json>(*value);
        ASSERT_FALSE(converted);
        EXPECT_TRUE(converted.error().is<LuaException>());
        auto array = (*engine)->lua_maybe_to<std::variant<JsonArray, LuaTable>>(*value);
        ASSERT_FALSE(array);
        EXPECT_TRUE(array.error().is<LuaException>());
        auto object = (*engine)->lua_maybe_to<std::variant<JsonObject, LuaTable>>(*value);
        ASSERT_FALSE(object);
        EXPECT_TRUE(object.error().is<LuaException>());
    }
    EXPECT_EQ(context->eval<int>("6 * 7"), 42);
}

TEST(LuaJsonTest, EmbeddedNullStringsRetainBytesAcrossLuaOperations) {
    auto engine = LuaEngine::create();
    ASSERT_TRUE(engine);
    auto context = (*engine)->create_context();
    ASSERT_TRUE(context);
    for (auto bytes :
         {std::string_view{}, std::string_view("\0", 1), std::string_view("\0a\0\0b\0", 6),
          std::string_view("before\0after", 12), std::string_view("你\0好", 7)}) {
        auto value = (*engine)->create_string(bytes);
        ASSERT_TRUE(value);
        EXPECT_EQ(value->length(), bytes.size());
        EXPECT_EQ(value->to_string().utf8(), bytes);
        EXPECT_EQ(value->view().utf8(), bytes);
        ASSERT_TRUE(context->set("value", *value));
        auto concatenated = context->eval<LuaString>("value .. '\\0tail'");
        ASSERT_TRUE(concatenated);
        std::string expected(bytes);
        expected.append("\0tail", 5);
        EXPECT_EQ(concatenated->length(), expected.size());
        EXPECT_EQ(concatenated->to_string().utf8(), expected);
        EXPECT_EQ(concatenated->view().utf8(), expected);
    }
}

TEST(LuaJsonTest, EmbeddedNullObjectKeysRemainDistinctDuringRoundTrip) {
    auto engine = LuaEngine::create();
    ASSERT_TRUE(engine);
    auto context = (*engine)->create_context();
    ASSERT_TRUE(context);
    ASSERT_TRUE(context->load(R"SCRIPT(
    function embeddedNull()
      return {
        key = "plain",
        ["key\0tail"] = "extended",
        ["\0key"] = "leading",
        nested = {"before\0after", "\0a\0\0b\0", "你\0好"}
      }
    end
  )SCRIPT"));
    Json expected = JsonObject{{"key", "plain"},
                               {String(std::string_view("key\0tail", 8)), "extended"},
                               {String(std::string_view("\0key", 4)), "leading"},
                               {"nested", JsonArray{String(std::string_view("before\0after", 12)),
                                                    String(std::string_view("\0a\0\0b\0", 6)),
                                                    String(std::string_view("你\0好", 7))}}};
    auto converted = context->invoke_path<Json>("embeddedNull");
    ASSERT_TRUE(converted);
    EXPECT_EQ(*converted, expected);
    ASSERT_TRUE(context->set("input", expected));
    auto selected = context->eval<Json>(R"SCRIPT(
    return {input.key, input["key\0tail"], input["\0key"], input.nested[1], input.nested[2], input.nested[3]}
  )SCRIPT");
    ASSERT_TRUE(selected);
    EXPECT_EQ(*selected, Json(JsonArray{"plain", "extended", "leading",
                                        String(std::string_view("before\0after", 12)),
                                        String(std::string_view("\0a\0\0b\0", 6)),
                                        String(std::string_view("你\0好", 7))}));
}

TEST(LuaJsonTest, NestedExportsKeepIndependentNullTrackingAcrossStackGrowth) {
    auto engine = LuaEngine::create();
    ASSERT_TRUE(engine);
    auto context = (*engine)->create_context();
    ASSERT_TRUE(context);
    Json branch = JsonObject{{"values", JsonArray{Json(), false, 0, ""}}};
    for (int i = 0; i < 32; ++i)
        branch = JsonArray{JsonObject{{"next", branch}}};
    ASSERT_TRUE(context->set_path("tree", Json(JsonArray{branch, branch})));
    auto result = context->eval<Json>(R"LUA(
        local a, b = tree[1], tree[2]
        for i = 1, 32 do a, b = a[1].next, b[1].next end
        a.values[1] = 42
        b.values[5] = nil
        return {a.values, b.values}
    )LUA");
    ASSERT_TRUE(result) << result.error().what();
    EXPECT_EQ(*result, (Json(JsonArray{JsonArray{42, false, 0, ""},
                                       JsonArray{Json(), false, 0, "", Json()}})));
}

TEST(LuaJsonTest, ExportRetainsImmutableRootAndRestoresStackOnLuaError) {
    auto engine = LuaEngine::create(false);
    ASSERT_TRUE(engine);
    auto context = (*engine)->create_context();
    ASSERT_TRUE(context);

    auto const binary = String(std::string_view("start\0end", 9));
    auto makeSource = [&]() -> Json {
        return JsonObject{
            {"nested", JsonArray{JsonObject{}, JsonArray{},
                                 JsonObject{{binary, binary}, {"null", Json()}}, Json()}}};
    };
    auto const expected = makeSource();
    Json source;
    bool pushing = false;
    bool replaced = false;
    auto exportJson = (*engine)->create_wrapped_function(
        [&](LuaStack stack) -> std::expected<int, StarException> {
            auto top = stack.top();
            pushing = true;
            auto pushed = stack.push(source);
            pushing = false;
            EXPECT_EQ(stack.top(), top + (pushed ? 1 : 0));
            if (!pushed)
                return std::unexpected(std::move(pushed.error()));
            return 1;
        });
    ASSERT_TRUE(exportJson);
    ASSERT_TRUE(context->set("exportJson", *exportJson));
    auto replaceSource = (*engine)->create_function([&] {
        if (!pushing || replaced)
            return false;
        source = Json("replacement");
        replaced = true;
        return true;
    });
    ASSERT_TRUE(replaceSource);
    ASSERT_TRUE(context->set("replaceSource", *replaceSource));
    ASSERT_TRUE(context->load(R"LUA(
    function exportWithHook(fail)
      debug.sethook(function()
        if replaceSource() and fail then error("interrupted JSON export") end
      end, "c")
      local ok, value = pcall(exportJson, true)
      debug.sethook()
      if not ok then error(value) end
      return value
    end
  )LUA"));
    for (bool fail : {true, false}) {
        source = makeSource();
        replaced = false;
        auto exported = context->invoke_path<Json>("exportWithHook", fail);
        EXPECT_TRUE(replaced);
        EXPECT_EQ(source, Json("replacement"));
        if (fail) {
            ASSERT_FALSE(exported);
            EXPECT_NE(std::string_view(exported.error().what()).find("interrupted JSON export"),
                      std::string_view::npos);
        } else {
            ASSERT_TRUE(exported) << exported.error().what();
            EXPECT_EQ(*exported, expected);
        }
    }
}
