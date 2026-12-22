import std;
import star.behavior_database;
import star.behavior_state;
import star.chat_types;
import star.collection_database;
import star.collision_block;
import star.json;
import star.json_extra;
import star.lua;
import star.lua_converters;
import star.lua_game_converters;
import star.string;

#include "gtest/gtest.h"

using namespace Star;

TEST(GameEnumNames, ChatAndBehaviorJsonBoundaries) {
    auto message = ChatReceivedMessage::create(
        JsonObject{{"context", JsonObject{{"mode", "rAdIoMeSsAgE"}}}});
    ASSERT_TRUE(message);
    EXPECT_EQ(message->context.mode, MessageContext::RadioMessage);
    EXPECT_TRUE(message->context.channelName.empty());
    EXPECT_EQ(message->fromConnection, 0u);
    auto encoded = message->to_json();
    ASSERT_TRUE(encoded);
    auto context = encoded->get("context");
    ASSERT_TRUE(context);
    EXPECT_EQ(context->get<String>("mode"), "RadioMessage");

    for (auto const& name : {String("unknown"), String(std::string("RadioMessage\0", 13)),
                             String(std::string(1, static_cast<char>(0xff)))}) {
        auto rejected =
            ChatReceivedMessage::create(JsonObject{{"context", JsonObject{{"mode", name}}}});
        EXPECT_FALSE(rejected);
    }
    EXPECT_FALSE(ChatReceivedMessage::create(JsonObject{{"context", JsonObject{}}}));
    message->context.mode = static_cast<MessageContext::Mode>(255);
    EXPECT_FALSE(message->to_json());

    auto parameter = json_to_node_parameter(JsonObject{{"type", "nUmBeR"}});
    ASSERT_TRUE(parameter);
    EXPECT_EQ(parameter->first, NodeParameterType::Number);
    ASSERT_TRUE(std::holds_alternative<Json>(parameter->second));
    EXPECT_TRUE(std::get<Json>(parameter->second).is_null());
    auto serialized = json_from_node_parameter(*parameter);
    ASSERT_TRUE(serialized);
    EXPECT_EQ(serialized->get<String>("type"), "number");
    auto output = json_to_node_output(JsonObject{{"type", "BoOl"}, {"key", Json()}});
    ASSERT_TRUE(output);
    EXPECT_EQ(output->type, NodeParameterType::Bool);
    EXPECT_FALSE(output->key);
    EXPECT_FALSE(output->ephemeral);
    for (auto const& name : {String("unknown"), String(std::string("number\0", 7)),
                             String(std::string(1, static_cast<char>(0xff)))}) {
        EXPECT_FALSE(json_to_node_parameter(JsonObject{{"type", name}}));
        EXPECT_FALSE(json_to_node_output(JsonObject{{"type", name}, {"key", Json()}}));
    }
    EXPECT_FALSE(json_to_node_parameter(JsonObject{}));
    parameter->first = static_cast<NodeParameterType>(255);
    EXPECT_FALSE(json_from_node_parameter(*parameter));
    output->type = static_cast<NodeParameterType>(255);
    EXPECT_FALSE(json_from_node_output(*output));
}

TEST(GameEnumNames, CollisionAndCollectionLuaBoundaries) {
    auto engine = LuaEngine::create();
    ASSERT_TRUE(engine);
    auto context = (*engine)->create_context();
    ASSERT_TRUE(context);
    CollisionSet collisions{CollisionKind::Block, CollisionKind::Null, CollisionKind::Platform};
    ASSERT_TRUE(context->set("collisions", collisions));
    auto names = context->eval<Json>("collisions");
    ASSERT_TRUE(names);
    EXPECT_EQ(*names, Json(JsonArray{"Null", "Platform", "Block"}));
    auto mixed = context->eval<CollisionSet>("{'bLoCk', 'NULL', 'pLaTfOrM'}");
    ASSERT_TRUE(mixed);
    EXPECT_TRUE(mixed->contains(CollisionKind::Block));
    EXPECT_TRUE(mixed->contains(CollisionKind::Null));
    EXPECT_TRUE(mixed->contains(CollisionKind::Platform));
    EXPECT_FALSE(mixed->contains(CollisionKind::Dynamic));
    EXPECT_FALSE(context->eval<CollisionSet>("{'unknown'}"));
    EXPECT_FALSE(context->eval<CollisionSet>("{string.char(255)}"));
    EXPECT_FALSE(context->eval<CollisionSet>("{'Block' .. string.char(0)}"));

    auto collection = context->eval<Collection>("{name='test', type='mOnStEr', title='Title'}");
    ASSERT_TRUE(collection);
    EXPECT_EQ(collection->type, CollectionType::Monster);
    ASSERT_TRUE(context->set("collection", *collection));
    EXPECT_EQ(context->eval<String>("collection.type"), "monster");
    EXPECT_FALSE(context->eval<Collection>("{name='test', type='unknown', title='Title'}"));
    EXPECT_FALSE(
        context->eval<Collection>("{name='test', type=string.char(255), title='Title'}"));
    EXPECT_FALSE(context->eval<Collection>("{name='test', title='Title'}"));
}
