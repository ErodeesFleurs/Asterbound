import star.json_extra;
import star.json;
import star.json_codec;
import star.data_stream_extra;
import star.id_map;
import star.list;
import star.rect;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.asset_path;
import star.casting;
import star.strong_typedef;
import star.rpc_promise;
import star.image;
import star.audio;
import star.map;
import star.set;
import star.vector;
import star.bi_map;
import star.color;
import star.string;
import star.game_types;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.listener;
import std;
import star.format;

import star.inspectable_entity;
import star.plant;
import star.damage_types;
import star.world_geometry;
import star.status_types;
import star.damage;
import star.entity;
import star.tile_damage;
import star.interaction_types;
import star.item_descriptor;
import star.celestial_coordinate;
import star.quest_descriptor;
import star.interactive_entity;
import star.collision_block;
import star.tile_entity;
import star.tile_modification;
import star.lua_root;
import star.force_regions;
import star.world;
import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
import star.physics_entity;
import star.movement_controller;
import star.mobile_entity;
import star.mixer;
import star.drawable;
import star.entity_rendering_types;
import star.animation;
import star.particle;
import star.matrix3;

import star.light_source;
import star.entity_rendering;
import star.event_isolation;

import star.particle_database;
import star.object_database;
import star.image_metadata_database;
import star.plant_database;

import star.plant_drop;

import star.data_stream_devices;

import star.net_compatibility;
import star.random;
import star.byte_array;
import star.math_common;
import star.algorithm;
namespace Star {

namespace {

// The object owner stays alive in the caller. Keep the iteration order used
// by JsonObject::keys(), without copying the keys or looking each one up again.
using TreeCandidate = std::pair<String const&, Json const&>;
using TreeCandidatePool = std::vector<TreeCandidate>;

TreeCandidatePool tree_candidate_pool(JsonObject const& object) {
    TreeCandidatePool pool;
    pool.reserve(object.size());
    for (auto [key, part] : object)
        pool.emplace_back(key, part);
    return pool;
}

// Base and crown only draw once, so they don't need an index allocation.
TreeCandidate pick_tree_candidate(JsonObject const& nonempty, RandomSource& random) {
    auto candidate = nonempty.begin();
    for (auto index = random.uniform_uint(nonempty.size() - 1); index != 0; --index)
        ++candidate;
    return *candidate;
}

std::expected<std::shared_ptr<JsonObject const>, StarException>
optional_tree_object(Json const& settings, String const& key) {
    auto value = settings.find(key);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (!*value || (*value)->get().is_null())
        return nullptr;
    return (*value)->get().object_ptr();
}

std::expected<double, StarException> tree_attachment_number(Json const& attachment,
                                                            String const& key) {
    auto value = attachment.get<double>(key);
    if (!value)
        return std::unexpected(std::move(value.error()));
    if (!is_finite(*value))
        return std::unexpected(PlantException::format("Tree attachment '{}' must be finite", key));
    return *value;
}

std::expected<Vec2F, StarException> tree_attachment_offset(Json const& attachment, Vec2F origin,
                                                           String const& xKey, String const& yKey) {
    auto x = tree_attachment_number(attachment, xKey);
    if (!x)
        return std::unexpected(std::move(x.error()));
    auto y = tree_attachment_number(attachment, yKey);
    if (!y)
        return std::unexpected(std::move(y.error()));
    // Retain the original double addition followed by float rounding.
    double nextX = origin.x() + *x / TILE_PIXELS;
    double nextY = origin.y() + *y / TILE_PIXELS;
    constexpr double LIMIT = std::numeric_limits<float>::max();
    if (nextX < -LIMIT || nextX > LIMIT || nextY < -LIMIT || nextY > LIMIT)
        return std::unexpected(
            PlantException::format("Tree attachment offset exceeds the float range"));
    return Vec2F(static_cast<float>(nextX), static_cast<float>(nextY));
}

}  // namespace

std::expected<std::shared_ptr<Plant>, StarException> Plant::create_uninitialized_(Root& root) {
    struct MakeShared final : Plant {
        explicit MakeShared(Root& root) : Entity(root), Plant(root) {}
    };
    auto entity = std::make_shared<MakeShared>(root);
    auto damageStatus = EntityTileDamageStatus::create();
    if (!damageStatus)
        return std::unexpected(std::move(damageStatus.error()));
    entity->tileDamageStatus_ = std::move(*damageStatus);
    return entity;
}

std::expected<std::shared_ptr<Plant>, StarException>
Plant::create(Root& root, TreeVariant const& config, std::uint64_t seed) {
    auto entity = create_uninitialized_(root);
    if (!entity)
        return entity;
    if (auto result = (*entity)->initialize_(config, seed); !result)
        return std::unexpected(std::move(result.error()));
    return entity;
}

std::expected<void, StarException> Plant::initialize_(TreeVariant const& config,
                                                      std::uint64_t seed) {
    if (!is_finite(config.stemHueShift) || !is_finite(config.foliageHueShift))
        return std::unexpected(PlantException::format("Tree hue shifts must be finite"));

    ceiling_ = config.ceiling;
    fallsWhenDead_ = true;
    definition_ = config.definition;
    descriptions_ = config.descriptions;
    ephemeral_ = config.ephemeral;
    tileDamageParameters_ = config.tileDamageParameters;

    auto stemDrops = (config.stemDropConfig.is_null() ? Json(JsonObject{}) : config.stemDropConfig)
                         .set("hueshift", config.stemHueShift);
    if (!stemDrops)
        return std::unexpected(std::move(stemDrops.error()));
    stemDropConfig_ = std::move(*stemDrops);
    auto foliageDrops =
        (config.foliageDropConfig.is_null() ? Json(JsonObject{}) : config.foliageDropConfig)
            .set("hueshift", config.foliageHueShift);
    if (!foliageDrops)
        return std::unexpected(std::move(foliageDrops.error()));
    foliageDropConfig_ = std::move(*foliageDrops);
    saplingDropConfig_ = JsonObject{
        {"stemName", config.stemName},
        {"stemHueShift", config.stemHueShift},
        {"foliageName", config.foliageName},
        {"foliageHueShift", config.foliageHueShift},
    };

    RandomSource random(seed);
    auto& windRandom = root().random();
    float rotationBase = windRandom.uniform_float() * 0.5f;
    auto nextRotation = [&] { return windRandom.uniform_float() + rotationBase; };

    Vec2F offset;
    int segment = 0;
    auto addPiece = [&](String const& file, float hue, Vec2F position, bool structural,
                        PlantPieceKind kind, float zLevel, RotationType rotation, float phase) {
        auto& piece = pieces_.emplace_back();
        piece.image = Star::format("{}?hueshift={}", file, hue);
        piece.offset = position;
        piece.segmentIdx = segment;
        piece.structuralSegment = structural;
        piece.kind = kind;
        piece.zLevel = zLevel;
        piece.rotationType = rotation;
        piece.rotationOffset = phase;
    };

    using LeafPool = std::optional<std::shared_ptr<JsonObject const>>;
    auto addLeaves =
        [&](LeafPool& pool, String const& poolKey, String const& candidateKey, Vec2F position,
            RotationType rotation,
            std::optional<float> sharedPhase = {}) -> std::expected<void, StarException> {
        if (!pool) {
            auto object = optional_tree_object(config.foliageSettings, poolKey);
            if (!object)
                return std::unexpected(std::move(object.error()));
            pool.emplace(std::move(*object));
        }
        if (!*pool)
            return {};
        auto const& object = **pool;
        auto leaf = object.find(candidateKey);
        if (leaf == object.end())
            return {};

        auto attachment = leaf->second.get("attachment");
        if (!attachment)
            return std::unexpected(std::move(attachment.error()));
        auto leafPosition = tree_attachment_offset(*attachment, position, "bx", "by");
        if (!leafPosition)
            return std::unexpected(std::move(leafPosition.error()));

        // Front before back. Base/trunk leaves draw independently; branch/crown
        // leaves share their stem's phase and must not advance the Root RNG.
        for (auto const& [imageKey, zLevel] : {std::pair{std::string_view("image"), 3.0f},
                                               std::pair{std::string_view("backimage"), -1.0f}}) {
            auto image = leaf->second.find(String(imageKey));
            if (!image)
                return std::unexpected(std::move(image.error()));
            if (!*image)
                continue;
            auto name = (*image)->get().string_ptr();
            if (!name)
                return std::unexpected(std::move(name.error()));
            if ((*name)->empty())
                continue;
            addPiece(AssetPath::relative_to(config.foliageDirectory, **name),
                     config.foliageHueShift, *leafPosition, false, Foliage, zLevel,
                     ceiling_ ? DontRotate : rotation, sharedPhase ? *sharedPhase : nextRotation());
        }
        return {};
    };

    auto stemFile = [&](Json const& part) -> std::expected<String, StarException> {
        auto name = part.get<String>("image");
        if (!name)
            return std::unexpected(std::move(name.error()));
        return AssetPath::relative_to(config.stemDirectory, *name);
    };
    auto applyAttachment = [&](Json const& attachment, String const& x,
                               String const& y) -> std::expected<void, StarException> {
        auto nextOffset = tree_attachment_offset(attachment, offset, x, y);
        if (!nextOffset)
            return std::unexpected(std::move(nextOffset.error()));
        offset = *nextOffset;
        return {};
    };

    {
        auto baseSettings = config.stemSettings.get("base");
        if (!baseSettings)
            return std::unexpected(std::move(baseSettings.error()));
        auto bases = baseSettings->object_ptr();
        if (!bases)
            return std::unexpected(std::move(bases.error()));
        if ((*bases)->empty())
            return std::unexpected(PlantException("Tree base candidate pool is empty"));
        auto [key, part] = pick_tree_candidate(**bases, random);
        auto attachment = part.get("attachment");
        if (!attachment)
            return std::unexpected(std::move(attachment.error()));
        if (auto result = applyAttachment(*attachment, "bx", "by"); !result)
            return std::unexpected(std::move(result.error()));
        auto file = stemFile(part);
        if (!file)
            return std::unexpected(std::move(file.error()));
        if (ceiling_) {
            auto assets = root().assets();
            if (!assets)
                return std::unexpected(std::move(assets.error()));
            auto image = (*assets)->image(*file);
            if (!image)
                return std::unexpected(std::move(image.error()));
            offset[1] = 1.0f - static_cast<float>((*image)->height()) / TILE_PIXELS;
        }
        addPiece(*file, config.stemHueShift, offset, true, Stem, 0.0f, DontRotate, nextRotation());
        LeafPool leaves;
        if (auto result = addLeaves(leaves, "baseLeaves", key, offset, RotateLeaves); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = applyAttachment(*attachment, "x", "y"); !result)
            return std::unexpected(std::move(result.error()));
        ++segment;
    }

    {
        auto middleSettings = config.stemSettings.get("middle");
        if (!middleSettings)
            return std::unexpected(std::move(middleSettings.error()));
        auto middles = middleSettings->object_ptr();
        if (!middles)
            return std::unexpected(std::move(middles.error()));
        auto minHeight = config.stemSettings.get<std::int64_t>("middleMinSize", 1);
        if (!minHeight)
            return std::unexpected(std::move(minHeight.error()));
        auto maxHeight = config.stemSettings.get<std::int64_t>("middleMaxSize", 6);
        if (!maxHeight)
            return std::unexpected(std::move(maxHeight.error()));
        if (*minHeight < 0 || *minHeight > *maxHeight ||
            *maxHeight >= std::numeric_limits<int>::max())
            return std::unexpected(PlantException::format("Invalid tree middle size range [{}, {}]",
                                                          *minHeight, *maxHeight));
        int middleHeight =
            static_cast<int>(*minHeight + random.uniform_uint(*maxHeight - *minHeight));
        auto middlePool = middleHeight != 0 ? tree_candidate_pool(**middles) : TreeCandidatePool{};
        if (middleHeight != 0 && middlePool.empty())
            return std::unexpected(PlantException::format("Tree middle candidate pool is empty"));

        auto branchSettings = config.stemSettings.find("branch");
        if (!branchSettings)
            return std::unexpected(std::move(branchSettings.error()));
        std::shared_ptr<JsonObject const> branches;
        if (*branchSettings) {
            auto object = (*branchSettings)->get().object_ptr();
            if (!object)
                return std::unexpected(std::move(object.error()));
            branches = std::move(*object);
        }

        // Build the branch index only when the first branch is attempted.
        TreeCandidatePool branchPool;
        float branchY = offset.y();
        std::optional<bool> alwaysBranch;
        LeafPool trunkLeaves, branchLeaves;
        for (int i = 0; i < middleHeight; ++i, ++segment) {
            auto const& [key, part] = middlePool[random.uniform_uint(middlePool.size() - 1)];
            auto attachment = part.get("attachment");
            if (!attachment)
                return std::unexpected(std::move(attachment.error()));
            if (auto result = applyAttachment(*attachment, "bx", "by"); !result)
                return std::unexpected(std::move(result.error()));
            auto file = stemFile(part);
            if (!file)
                return std::unexpected(std::move(file.error()));
            addPiece(*file, config.stemHueShift, offset, true, Stem, 1.0f, DontRotate,
                     nextRotation());
            if (auto result = addLeaves(trunkLeaves, "trunkLeaves", key, offset, RotateLeaves);
                !result)
                return std::unexpected(std::move(result.error()));
            if (auto result = applyAttachment(*attachment, "x", "y"); !result)
                return std::unexpected(std::move(result.error()));

            while (branches && !branches->empty() && offset.y() >= branchY) {
                if (branchPool.empty())
                    branchPool = tree_candidate_pool(*branches);
                auto const& [branchKey, branch] =
                    branchPool[random.uniform_uint(branchPool.size() - 1)];
                auto branchAttachment = branch.get("attachment");
                if (!branchAttachment)
                    return std::unexpected(std::move(branchAttachment.error()));
                auto height = tree_attachment_number(*branchAttachment, "h");
                if (!height)
                    return std::unexpected(std::move(height.error()));
                double step = *height / TILE_PIXELS;
                if (step <= 0.0 || step > std::numeric_limits<float>::max())
                    return std::unexpected(PlantException::format(
                        "Tree branch height must be positive and fit in a float"));
                float h = static_cast<float>(step);
                if (h == 0.0f)
                    return std::unexpected(
                        PlantException::format("Tree branch height rounds to zero"));
                if (offset.y() < branchY + h / 2.0f)
                    break;

                auto branchPosition =
                    tree_attachment_offset(*branchAttachment, Vec2F(offset.x(), branchY), "bx",
                                           "by");
                if (!branchPosition)
                    return std::unexpected(std::move(branchPosition.error()));
                if (!alwaysBranch) {
                    auto value = config.stemSettings.get<bool>("alwaysBranch", false);
                    if (!value)
                        return std::unexpected(std::move(value.error()));
                    alwaysBranch = *value;
                }
                bool addBranch = *alwaysBranch || random.uniform_uint(2 + i) != 0;
                // The skipped-branch step historically kept double precision.
                double next = addBranch
                                  ? static_cast<double>(branchY) + h
                                  : branchY + step / static_cast<float>(1 + random.uniform_uint(4));
                if (next > std::numeric_limits<float>::max())
                    return std::unexpected(
                        PlantException::format("Tree branch position exceeds the float range"));
                float nextY = static_cast<float>(next);
                if (nextY <= branchY)
                    return std::unexpected(PlantException::format(
                        "Tree branch height cannot advance the branch position"));
                branchY = nextY;
                if (addBranch) {
                    float phase = nextRotation();
                    auto branchFile = stemFile(branch);
                    if (!branchFile)
                        return std::unexpected(std::move(branchFile.error()));
                    addPiece(*branchFile, config.stemHueShift, *branchPosition, false, Stem, 0.0f,
                             ceiling_ ? DontRotate : RotateBranch, phase);
                    if (auto result = addLeaves(branchLeaves, "branchLeaves", branchKey,
                                                *branchPosition, RotateLeaves, phase);
                        !result)
                        return std::unexpected(std::move(result.error()));
                }
            }
        }
    }

    auto crowns = optional_tree_object(config.stemSettings, "crown");
    if (!crowns)
        return std::unexpected(std::move(crowns.error()));
    if (*crowns && !(*crowns)->empty()) {
        auto [key, part] = pick_tree_candidate(**crowns, random);
        auto attachment = part.get("attachment");
        if (!attachment)
            return std::unexpected(std::move(attachment.error()));
        if (auto result = applyAttachment(*attachment, "bx", "by"); !result)
            return std::unexpected(std::move(result.error()));
        float phase = nextRotation();
        auto file = stemFile(part);
        if (!file)
            return std::unexpected(std::move(file.error()));
        addPiece(*file, config.stemHueShift, offset, false, Stem, 0.0f,
                 ceiling_ ? DontRotate : RotateCrownBranch, phase);
        LeafPool leaves;
        if (auto result = addLeaves(leaves, "crownLeaves", key, offset, RotateCrownLeaves, phase);
            !result)
            return std::unexpected(std::move(result.error()));
    }

    // Preserve the original sort (including its order for equal z levels).
    std::sort(pieces_.begin(), pieces_.end(),
              [](PlantPiece const& a, PlantPiece const& b) { return a.zLevel < b.zLevel; });
    if (auto result = initialize_piece_geometry_(); !result)
        return std::unexpected(std::move(result.error()));
    return setup_net_states_();
}

std::expected<Json, StarException> Plant::disk_store() const {
    auto damage = tileDamageParameters_.to_json();
    if (!damage)
        return std::unexpected(std::move(damage.error()));
    auto pieces = write_pieces_to_json_();
    if (!pieces)
        return std::unexpected(std::move(pieces.error()));
    return JsonObject{
        {"tilePosition", json_from_vec2i(tilePosition_)},
        {"ceiling", ceiling_},
        {"stemDropConfig", stemDropConfig_},
        {"foliageDropConfig", foliageDropConfig_},
        {"saplingDropConfig", saplingDropConfig_},
        {"descriptions", descriptions_},
        {"ephemeral", ephemeral_},
        {"tileDamageParameters", std::move(*damage)},
        {"fallsWhenDead", fallsWhenDead_},
        {"pieces", std::move(*pieces)},
    };
}

std::expected<ByteArray, StarException> Plant::net_store(NetCompatibilityRules rules) const {
    DataStreamBuffer ds;
    ds.set_stream_compatibility_version(rules);
    if (auto result = ds.viwrite(tilePosition_[0]); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.viwrite(tilePosition_[1]); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds << ceiling_ << stemDropConfig_ << foliageDropConfig_ << saplingDropConfig_
                         << descriptions_ << ephemeral_ << tileDamageParameters_ << fallsWhenDead_;
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = tileDamageStatus_->net_store(ds, rules); !result)
        return std::unexpected(std::move(result.error()));
    auto pieces = write_pieces_();
    if (!pieces)
        return std::unexpected(std::move(pieces.error()));
    if (auto result = ds.write(*pieces); !result)
        return std::unexpected(std::move(result.error()));
    return ds.take_data();
}

std::expected<std::shared_ptr<Plant>, StarException>
Plant::create(Root& root, GrassVariant const& config, std::uint64_t seed) {
    auto entity = create_uninitialized_(root);
    if (!entity)
        return entity;
    if (auto result = (*entity)->initialize_(config, seed); !result)
        return std::unexpected(std::move(result.error()));
    return entity;
}

std::expected<void, StarException> Plant::initialize_(GrassVariant const& config,
                                                      std::uint64_t seed) {
    if (!is_finite(config.hueShift))
        return std::unexpected(PlantException::format("Grass hue shift must be finite"));
    definition_ = config.definition;
    ceiling_ = config.ceiling;
    descriptions_ = config.descriptions;
    ephemeral_ = config.ephemeral;
    tileDamageParameters_ = config.tileDamageParameters;

    RandomSource random(seed);
    auto image = random.sample_ref(config.images);
    if (!image)
        return std::unexpected(std::move(image.error()));
    auto imageName = AssetPath::relative_to(config.directory, image->get());

    Vec2F offset;
    if (ceiling_) {
        auto metadata = root().content().get<ImageMetadataDatabase>();
        if (!metadata)
            return std::unexpected(std::move(metadata.error()));
        auto size = (*metadata)->image_size(imageName);
        if (!size)
            return std::unexpected(std::move(size.error()));
        offset[1] = 1.0f - static_cast<float>(size->y()) / TILE_PIXELS;
    }

    auto& piece = pieces_.emplace_back();
    piece.image = Star::format("{}?hueshift={}", imageName, config.hueShift);
    piece.offset = offset;
    piece.structuralSegment = true;
    if (auto result = initialize_piece_geometry_(); !result)
        return std::unexpected(std::move(result.error()));
    return setup_net_states_();
}

std::expected<std::shared_ptr<Plant>, StarException>
Plant::create(Root& root, BushVariant const& config, std::uint64_t seed) {
    auto entity = create_uninitialized_(root);
    if (!entity)
        return entity;
    if (auto result = (*entity)->initialize_(config, seed); !result)
        return std::unexpected(std::move(result.error()));
    return entity;
}

std::expected<void, StarException> Plant::initialize_(BushVariant const& config,
                                                      std::uint64_t seed) {
    if (!is_finite(config.baseHueShift) || !is_finite(config.modHueShift))
        return std::unexpected(PlantException::format("Bush hue shifts must be finite"));
    definition_ = config.definition;
    ceiling_ = config.ceiling;
    descriptions_ = config.descriptions;
    ephemeral_ = config.ephemeral;
    tileDamageParameters_ = config.tileDamageParameters;

    RandomSource random(seed);
    auto selected = random.sample_ref(config.shapes);
    if (!selected)
        return std::unexpected(std::move(selected.error()));
    auto const& shape = selected->get();
    auto imageName = AssetPath::relative_to(config.directory, shape.image);

    Vec2F offset;
    if (ceiling_) {
        auto assets = root().assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto image = (*assets)->image(imageName);
        if (!image)
            return std::unexpected(std::move(image.error()));
        offset[1] = 1.0f - static_cast<float>((*image)->height()) / TILE_PIXELS;
    }
    {
        auto& piece = pieces_.emplace_back();
        piece.image = Star::format("{}?hueshift={}", imageName, config.baseHueShift);
        piece.offset = offset;
        piece.structuralSegment = true;
    }
    if (!shape.mods.empty()) {
        auto mod = random.sample_ref(shape.mods);
        if (!mod)
            return std::unexpected(std::move(mod.error()));
        if (!mod->get().empty()) {
            auto& piece = pieces_.emplace_back();
            piece.image =
                Star::format("{}?hueshift={}", AssetPath::relative_to(config.directory, mod->get()),
                             config.modHueShift);
            piece.offset = offset;
        }
    }
    if (auto result = initialize_piece_geometry_(); !result)
        return std::unexpected(std::move(result.error()));
    return setup_net_states_();
}

std::expected<std::shared_ptr<Plant>, StarException> Plant::create(Root& root,
                                                                   Json const& diskStore) {
    auto entity = create_uninitialized_(root);
    if (!entity)
        return entity;
    if (auto result = (*entity)->initialize_(diskStore); !result)
        return std::unexpected(std::move(result.error()));
    return entity;
}

std::expected<void, StarException> Plant::initialize_(Json const& diskStore) {
    auto position = diskStore.get("tilePosition");
    if (!position)
        return std::unexpected(std::move(position.error()));
    auto tilePosition = position->as<Vec2I>();
    if (!tilePosition)
        return std::unexpected(std::move(tilePosition.error()));
    tilePosition_ = *tilePosition;
    auto ceiling = diskStore.get<bool>("ceiling");
    if (!ceiling)
        return std::unexpected(std::move(ceiling.error()));
    ceiling_ = *ceiling;
    auto stemDrop = diskStore.get("stemDropConfig");
    if (!stemDrop)
        return std::unexpected(std::move(stemDrop.error()));
    stemDropConfig_ = std::move(*stemDrop);
    auto foliageDrop = diskStore.get("foliageDropConfig");
    if (!foliageDrop)
        return std::unexpected(std::move(foliageDrop.error()));
    foliageDropConfig_ = std::move(*foliageDrop);
    auto saplingDrop = diskStore.get("saplingDropConfig");
    if (!saplingDrop)
        return std::unexpected(std::move(saplingDrop.error()));
    saplingDropConfig_ = std::move(*saplingDrop);
    auto descriptions = diskStore.get("descriptions");
    if (!descriptions)
        return std::unexpected(std::move(descriptions.error()));
    descriptions_ = std::move(*descriptions);
    auto ephemeral = diskStore.get<bool>("ephemeral");
    if (!ephemeral)
        return std::unexpected(std::move(ephemeral.error()));
    ephemeral_ = *ephemeral;
    auto assets = root().assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto damageJson = diskStore.get("tileDamageParameters");
    if (!damageJson)
        return std::unexpected(std::move(damageJson.error()));
    auto damage = TileDamageParameters::create(*std::move(*assets), std::move(*damageJson));
    if (!damage)
        return std::unexpected(std::move(damage.error()));
    tileDamageParameters_ = std::move(*damage);
    auto falls = diskStore.get<bool>("fallsWhenDead");
    if (!falls)
        return std::unexpected(std::move(falls.error()));
    fallsWhenDead_ = *falls;
    auto pieces = diskStore.get("pieces");
    if (!pieces)
        return std::unexpected(std::move(pieces.error()));
    if (auto result = read_pieces_from_json_(*pieces); !result)
        return std::unexpected(std::move(result.error()));
    return setup_net_states_();
}

std::expected<std::shared_ptr<Plant>, StarException>
Plant::create(Root& root, ByteArray const& netStore, NetCompatibilityRules rules) {
    auto entity = create_uninitialized_(root);
    if (!entity)
        return entity;
    if (auto result = (*entity)->initialize_(netStore, rules); !result)
        return std::unexpected(std::move(result.error()));
    return entity;
}

std::expected<void, StarException> Plant::initialize_(ByteArray const& netStore,
                                                      NetCompatibilityRules rules) {
    DataStreamReader ds(netStore.span());
    ds.set_stream_compatibility_version(rules);
    if (auto result = ds.viread(tilePosition_[0]); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds.viread(tilePosition_[1]); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = ds >> ceiling_ >> stemDropConfig_ >> foliageDropConfig_ >>
                      saplingDropConfig_ >> descriptions_ >> ephemeral_ >> tileDamageParameters_ >>
                      fallsWhenDead_;
        !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = tileDamageStatus_->net_load(ds, rules); !result)
        return std::unexpected(std::move(result.error()));
    auto pieces = ds.read<ByteArray>();
    if (!pieces)
        return std::unexpected(std::move(pieces.error()));
    if (auto result = pieces->empty() ? initialize_piece_geometry_() : read_pieces_(*pieces);
        !result)
        return std::unexpected(std::move(result.error()));
    return setup_net_states_();
}

Plant::Plant(Root& root) : Entity(root) {
    track_footprint();
}

EntityType Plant::entity_type() const {
    return EntityType::Plant;
}

void Plant::describe_definition_(ExceptionSummary::EntityDetail& detail,
                                 std::shared_ptr<PlantDefinition const> const& definition,
                                 Json const& sapling) {
    if (definition) {
        add_entity_asset(detail, definition->origin);
        if (definition->kind != PlantDefinition::Kind::Tree) {
            detail.name = definition->name.utf8();
            detail.fields.emplace_back("Plant type",
                                       definition->kind == PlantDefinition::Kind::Grass ? "Grass"
                                                                                        : "Bush");
            if (!definition->modName.empty())
                detail.fields.emplace_back("Bush mod", definition->modName.utf8());
            return;
        }
    }

    // Saved plants and network replicas can retain sapling names, but not the
    // original catalog. Never infer a config path from a currently installed stem.
    if (sapling.type() != Json::Type::Object)
        return;
    auto stem = sapling.opt<String>("stemName");
    if (stem && *stem)
        detail.name = std::move(**stem).utf8();
    auto foliage = sapling.opt<String>("foliageName");
    if (foliage && *foliage && !(**foliage).empty())
        detail.fields.emplace_back("Foliage", std::move(**foliage).utf8());
    if (definition || !detail.name.empty() || (foliage && *foliage))
        detail.fields.emplace_back("Plant type", "Tree");
}

void Plant::describe_entity(ExceptionSummary::EntityDetail& detail) const {
    describe_definition_(detail, definition_, saplingDropConfig_);
    if (detail.configPath.empty() && !pieces_.empty())
        add_entity_image(detail, root(), pieces_.front().imagePath.basePath);
}

std::expected<void, StarException> Plant::init(World& world, EntityId entityId, EntityMode mode) {
    if (auto initialized = Entity::init(world, entityId, mode); !initialized)
        return std::unexpected(std::move(initialized.error()));
    tilePosition_ = world.geometry().xwrap(tilePosition_);
    return {};
}

std::expected<std::pair<ByteArray, std::uint64_t>, StarException>
Plant::write_net_state(std::uint64_t fromVersion, NetCompatibilityRules rules) {
    return netGroup_.write_net_state(fromVersion, rules);
}

std::expected<void, StarException>
Plant::read_net_state(ByteArray const& data, float interpolationTime, NetCompatibilityRules rules) {
    if (auto read = netGroup_.read_net_state(data, interpolationTime, rules); !read)
        return std::unexpected(std::move(read.error()));
    if (piecesUpdatePending_)
        return load_net_states_();
    return {};
}

std::expected<void, StarException> Plant::enable_interpolation(float extrapolationHint) {
    // Only enable plant interpolation when it actually matters, for things that
    // generate PlantDrops so that they match when the PlantDrops appear.
    if (fallsWhenDead_)
        return netGroup_.enable_net_interpolation(extrapolationHint);
    return {};
}

std::expected<void, StarException> Plant::disable_interpolation() {
    return netGroup_.disable_net_interpolation();
}

std::expected<String, StarException> Plant::description() const {
    return descriptions_.get<String>("description");
}

Vec2F Plant::position() const {
    return Vec2F(tilePosition_);
}

RectF Plant::meta_bound_box() const {
    return pieceGeometry_.metaBoundBox;
}

bool Plant::ephemeral() const {
    return ephemeral_;
}

Vec2I Plant::tile_position() const {
    return tilePosition_;
}

std::expected<void, StarException> Plant::set_tile_position(Vec2I const& tilePosition) {
    if (tilePosition_ != tilePosition) {
        tilePosition_ = tilePosition;
        footprint_changed();
    }
    return {};
}

List<Vec2I> Plant::spaces() const {
    return pieceGeometry_.spaces;
}

List<Vec2I> Plant::roots() const {
    return pieceGeometry_.roots;
}

Vec2I Plant::primary_root() const {
    return ceiling_ ? Vec2I(0, 1) : Vec2I(0, -1);
}

bool Plant::ceiling() const {
    return ceiling_;
}

std::expected<bool, StarException> Plant::should_destroy() const {
    return broken_ || pieces_.empty();
}

std::expected<bool, StarException> Plant::check_broken() {
    if (broken_)
        return true;

    if (pendingFall_) {
        auto currentWorld = world();
        if (!currentWorld)
            return std::unexpected(std::move(currentWorld.error()));
        if (auto resumed = resume_felling_(currentWorld->get()); !resumed)
            return std::unexpected(std::move(resumed.error()));
        return false;
    }

    auto supported = all_spaces_occupied(pieceGeometry_.roots);
    if (!supported)
        return std::unexpected(std::move(supported.error()));
    if (!*supported && fallsWhenDead_) {
        auto currentWorld = world();
        if (!currentWorld)
            return std::unexpected(std::move(currentWorld.error()));
        if (auto fallen =
                break_at_position_(currentWorld->get(), tilePosition_, Vec2F(tilePosition_));
            !fallen)
            return std::unexpected(std::move(fallen.error()));
        return false;
    }

    if (*supported) {
        auto obstructed = any_spaces_occupied(pieceGeometry_.spaces);
        if (!obstructed)
            return std::unexpected(std::move(obstructed.error()));
        broken_ = *obstructed;
    } else {
        broken_ = true;
    }
    return broken_;
}

List<Plant::PlantPiece> Plant::pieces() const {
    return pieces_;
}

RectF Plant::interactive_bound_box() const {
    return pieceGeometry_.boundBox;
}

std::expected<Plant::PieceGeometry, StarException>
Plant::prepare_piece_geometry_(List<PlantPiece>& pieces) const {
    if (!pieces.empty()) {
        auto metadata = root().content().get<ImageMetadataDatabase>();
        if (!metadata)
            return std::unexpected(std::move(metadata.error()));

        for (auto& piece : pieces) {
            piece.imagePath = piece.image;
            auto size = (*metadata)->image_size(piece.imagePath);
            if (!size)
                return std::unexpected(std::move(size.error()));
            auto occupied = (*metadata)->image_spaces(piece.imagePath, piece.offset * TILE_PIXELS,
                                                      PLANT_SCAN_THRESHOLD, piece.flip);
            if (!occupied)
                return std::unexpected(std::move(occupied.error()));
            piece.imageSize = *size;
            piece.spaces = Set<Vec2I>::from(std::move(*occupied));
        }
    }
    return derive_piece_geometry_(pieces);
}

Plant::PieceGeometry Plant::derive_piece_geometry_(List<PlantPiece> const& pieces) const {
    Set<Vec2I> spaces;
    // The origin remains occupied even when the base image contributes no tiles.
    spaces.add({0, 0});
    for (auto const& piece : pieces)
        spaces.insert_range(piece.spaces);

    PieceGeometry geometry;
    geometry.spaces.reserve(spaces.size());
    RectI bounds = RectI::null();
    int const rootY = primary_root()[1];
    for (auto const& space : spaces) {
        geometry.spaces.push_back(space);
        bounds.combine(space);
        if (space[1] == 0)
            geometry.roots.emplace_back(space[0], rootY);
    }
    geometry.boundBox = RectF(bounds);
    // The visual box includes the last occupied tile and a one-tile margin.
    geometry.metaBoundBox =
        RectF(geometry.boundBox.min() - Vec2F(1, 1), geometry.boundBox.max() + Vec2F(2, 2));
    return geometry;
}

void Plant::commit_piece_geometry_(PieceGeometry&& geometry) {
    // Breaking the canopy can shrink the indexed box without moving a root.
    if (pieceGeometry_.roots != geometry.roots ||
        pieceGeometry_.metaBoundBox != geometry.metaBoundBox)
        footprint_changed();
    pieceGeometry_ = std::move(geometry);
}

std::expected<void, StarException> Plant::initialize_piece_geometry_() {
    auto geometry = prepare_piece_geometry_(pieces_);
    if (!geometry)
        return std::unexpected(std::move(geometry.error()));
    commit_piece_geometry_(std::move(*geometry));
    return {};
}

std::expected<void, StarException> Plant::replace_pieces_(List<PlantPiece>&& pieces) {
    auto geometry = prepare_piece_geometry_(pieces);
    if (!geometry)
        return std::unexpected(std::move(geometry.error()));

    pieces_ = std::move(pieces);
    commit_piece_geometry_(std::move(*geometry));
    piecesUpdated_ = true;
    return {};
}

namespace {
constexpr float PLANT_WIND_PERIOD = 628.32f;
}

std::expected<void, StarException> Plant::tick_wind_(float dt) {
    previousWindTime_ = windTime_;
    previousWindLevel_ = windLevel_;
    windTime_ = std::fmod(windTime_ + dt, PLANT_WIND_PERIOD);
    auto activeWorld = world();
    if (!activeWorld)
        return std::unexpected(std::move(activeWorld.error()));
    // A failed world publication need not be followed by another hit or a break check.
    if (pendingFall_) {
        if (auto resumed = resume_felling_(activeWorld->get()); !resumed)
            return resumed;
    }
    auto wind = activeWorld->get().wind_level(Vec2F(tilePosition_));
    if (!wind)
        return std::unexpected(std::move(wind.error()));
    windLevel_ = *wind;
    return {};
}

std::expected<void, StarException> Plant::tick_master_(float dt) {
    if (auto wind = tick_wind_(dt); !wind)
        return wind;
    if (tileDamageStatus_->damaged())
        tileDamageStatus_->recover(tileDamageParameters_, dt);
    return {};
}

std::expected<void, StarException> Plant::update(float dt, std::uint64_t) {
    if (is_master())
        return tick_master_(dt);
    if (auto wind = tick_wind_(dt); !wind)
        return wind;
    if (tileDamageStatus_->damaged() && !tileDamageStatus_->damage_protected()) {
        float damageEffect = tileDamageStatus_->damage_effect_percentage();
        windTime_ += damageEffect * 10 * dt;
        windLevel_ += damageEffect * 20;
    }
    if (auto ticked = netGroup_.tick_net_interpolation(dt); !ticked)
        return std::unexpected(std::move(ticked.error()));
    if (piecesUpdatePending_)
        return load_net_states_();
    return {};
}

std::expected<void, StarException>
Plant::prepare_sound_(Root& root, Json const& config, String const& mode,
                      std::optional<Json>& selected, std::shared_ptr<AudioInstance>& pending) {
    auto skip = [&](StarException error) {
        return recover_event_error(root.logger(), "Preparing plant sound", std::move(error));
    };
    if (!selected) {
        auto sounds = config.get("sounds", JsonObject());
        if (!sounds)
            return skip(std::move(sounds.error()));
        auto options = sounds->find(mode);
        if (!options)
            return skip(std::move(options.error()));
        if (!*options || (*options)->get().is_null())
            return {};
        auto array = (*options)->get().array_ptr();
        if (!array)
            return skip(std::move(array.error()));
        if ((*array)->empty())
            return {};
        auto sound = root.random().sample_ref(**array);
        if (!sound)
            return std::unexpected(std::move(sound.error()));
        selected = sound->get();
    }
    auto file = selected->get<String>("file");
    if (!file)
        return skip(std::move(file.error()));
    auto volume = selected->get<float>("volume", 1.0f);
    if (!volume)
        return skip(std::move(volume.error()));
    if (!is_finite(*volume))
        return skip(JsonException("Plant sound volume must be finite"));
    auto assets = root.assets();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto audio = (*assets)->audio(*file);
    if (!audio)
        return skip(std::move(audio.error()));
    auto instance = AudioInstance::create(**audio);
    if (!instance)
        return skip(std::move(instance.error()));
    (*instance)->set_volume(*volume);
    pending = std::move(*instance);
    return {};
}

std::expected<bool, StarException> Plant::submit_damage_effect_(RenderCallback& callback,
                                                                DamageEffect& effect) {
    auto prepareParticles = [&]() -> std::expected<void, StarException> {
        auto config =
            stemDropConfig_.get("particles", JsonObject()).and_then([](Json const& particles) {
                return particles.get("damageTree", JsonObject());
            });
        if (!config)
            return std::unexpected(std::move(config.error()));
        auto options = config->find("options");
        if (!options)
            return std::unexpected(std::move(options.error()));
        auto hue = stemDropConfig_.get<float>("hueshift", 0);
        if (!hue)
            return std::unexpected(std::move(hue.error()));
        if (!is_finite(*hue))
            return std::unexpected(
                PlantException("Plant damage particle hue shift must be finite"));
        auto density = config->get<float>("density", 1);
        if (!density)
            return std::unexpected(std::move(density.error()));
        double roundedCount = std::ceil(static_cast<double>(*density));
        if (!is_finite(*density) || *density < 0 ||
            roundedCount > std::numeric_limits<std::uint32_t>::max())
            return std::unexpected(PlantException("Plant damage particle count is out of range"));
        if (*options && !(*options)->get().is_null()) {
            auto array = (*options)->get().array_ptr();
            if (!array)
                return std::unexpected(std::move(array.error()));
            if (!(*array)->empty()) {
                effect.remaining = static_cast<std::uint32_t>(roundedCount);
                effect.particleOptions = std::move(*array);
            }
        }
        effect.hueShift = *hue / 360.0f;
        return {};
    };
    if (!effect.particlesPrepared) {
        if (auto prepared = prepareParticles(); !prepared) {
            auto recovered = recover_event_error<PlantException>(
                root().logger(), "Preparing plant damage particles", std::move(prepared.error()));
            if (!recovered)
                return std::unexpected(std::move(recovered.error()));
        }
        effect.particlesPrepared = true;
    }

    auto& random = root().random();
    std::shared_ptr<ParticleDatabase const> database;
    constexpr std::size_t PARTICLE_SAMPLE_BUDGET = 256;
    for (std::size_t budget = PARTICLE_SAMPLE_BUDGET; effect.remaining != 0 && budget != 0;
         --budget, --effect.remaining) {
        if (!effect.pendingParticle) {
            if (!effect.selectedParticle) {
                auto selected = random.sample_ref(*effect.particleOptions);
                if (!selected)
                    return std::unexpected(std::move(selected.error()));
                effect.selectedParticle = selected->get();
            }
            auto const& spec = *effect.selectedParticle;
            // Null and empty containers are intentional blanks. A string is
            // a named particle, not a container to query with Json::size().
            if (spec.is_null() || ((spec.type() == Json::Type::Object ||
                                    spec.type() == Json::Type::Array) &&
                                   spec.size() == 0)) {
                effect.selectedParticle.reset();
                continue;
            }
            if (!database) {
                auto loaded = root().content().get<ParticleDatabase>();
                if (!loaded)
                    return std::unexpected(std::move(loaded.error()));
                database = std::move(*loaded);
            }
            auto particle = database->particle(spec);
            if (!particle) {
                auto recovered = recover_event_error(
                    root().logger(), "Creating plant damage particle", std::move(particle.error()));
                if (!recovered)
                    return std::unexpected(std::move(recovered.error()));
                effect.selectedParticle.reset();
                // No other sample in a single-option burst can succeed.
                if (effect.particleOptions->size() == 1) {
                    effect.remaining = 0;
                    break;
                }
                continue;
            }
            particle->color.hue_shift(effect.hueShift);
            if (!particle->string.empty()) {
                particle->string = Star::format("{}?hueshift={}", particle->string, effect.hueShift);
                particle->image = particle->string;
            }
            particle->position = {effect.offset.x() + random.uniform_float(),
                                  effect.offset.y() + random.uniform_float()};
            particle->translate(effect.origin);
            effect.pendingParticle = std::move(*particle);
        }
        if (auto added = callback.add_particle(std::move(*effect.pendingParticle)); !added)
            return std::unexpected(std::move(added.error()));
        effect.pendingParticle.reset();
        effect.selectedParticle.reset();
    }
    if (effect.remaining != 0)
        return false;

    if (!effect.pendingAudio) {
        auto prepared = prepare_sound_(root(), stemDropConfig_, "damageTree", effect.selectedSound,
                                       effect.pendingAudio);
        if (!prepared)
            return std::unexpected(std::move(prepared.error()));
        if (!effect.pendingAudio)
            return true;
        effect.pendingAudio->set_position(
            effect.origin + Vec2F(effect.offset.x() + random.uniform_float(),
                                  effect.offset.y() + random.uniform_float()));
    }
    if (auto added = callback.add_audio(effect.pendingAudio); !added)
        return std::unexpected(std::move(added.error()));
    return true;
}

bool Plant::has_pending_render_events() const {
    return damageEffect_ || (tileDamageEvent_ && stemDropConfig_.type() == Json::Type::Object);
}

std::expected<void, StarException> Plant::collect_render_events(RenderCallback& callback) {
    if (damageEffect_) {
        auto completed = submit_damage_effect_(callback, *damageEffect_);
        if (!completed)
            return std::unexpected(std::move(completed.error()));
        if (*completed)
            damageEffect_.reset();
        return {};
    }

    auto damageOffset = root().random().uniform_float(-0.1f, 0.1f);
    if (!damageOffset)
        return std::unexpected(std::move(damageOffset.error()));
    presentationDamageXOffset_ = *damageOffset * tileDamageStatus_->damage_effect_percentage();
    if (!std::exchange(tileDamageEvent_, false) || stemDropConfig_.type() != Json::Type::Object)
        return {};

    DamageEffect effect{position(), {tileDamageX_, tileDamageY_}};
    auto completed = submit_damage_effect_(callback, effect);
    if (!completed || !*completed)
        damageEffect_ = std::make_unique<DamageEffect>(std::move(effect));
    if (!completed)
        return std::unexpected(std::move(completed.error()));
    return {};
}

std::expected<void, StarException> Plant::render(RenderCallback& renderCallback) {
    AssetRenderScope rendering(entity_render_context(*this, RENDER_LAYER_PLANT));
    constexpr float PIXEL_SIZE = 1.0f / TILE_PIXELS;
    auto worldPosition = position();
    auto baseTransform = Mat3F::scaling(PIXEL_SIZE);
    bool sway = in_world() && (windLevel_ != 0.0f || previousWindLevel_ != 0.0f);
    // Grass and ceiling plants need no wind sample; rotating pieces share one.
    struct WindSample {
        float phase;
        float positionPhase;
        float sign;
        float intensity;
        float bias;
    };
    std::optional<WindSample> wind;

    for (auto const& piece : pieces_) {
        auto size = Vec2F(piece.imageSize) / TILE_PIXELS;
        Vec2F offset = piece.offset;
        if (ceiling_ ? offset.y() <= tileDamageY_ : offset.y() + size.y() >= tileDamageY_)
            offset[0] += presentationDamageXOffset_;

        // The plant image is already validated and does not need centering.
        Drawable drawable;
        drawable.part = Drawable::ImagePart{piece.imagePath, baseTransform};
        drawable.position = offset;
        if (piece.flip)
            drawable.scale(Vec2F(-1, 1));

        if (piece.rotationType != DontRotate) {
            float rotation = 0.0f;
            if (sway) {
                if (!wind) {
                    float interpolation =
                        std::clamp(renderCallback.presentation().interpolation(), 0.0f, 1.0f);
                    float level = std::lerp(previousWindLevel_, windLevel_, interpolation);
                    float intensity = std::fabs(level);
                    wind.emplace(windTime_ + std::remainder(previousWindTime_ - windTime_,
                                                            PLANT_WIND_PERIOD) *
                                                 (1.0f - interpolation),
                                 worldPosition.x() / 10.0f, std::copysign(0.00117f, level),
                                 intensity, intensity / 300.0f);
                }
                rotation =
                    wind->sign *
                    (std::sin(wind->phase + piece.rotationOffset * 1.4f + wind->positionPhase) *
                         wind->intensity -
                     wind->bias);
            }
            if (piece.rotationType == RotateCrownBranch ||
                piece.rotationType == RotateCrownLeaves) {
                drawable.rotate(rotation * 0.7f, piece.offset + Vec2F(size.x() / 2.0f, 0));
                drawable.translate(Vec2F(0, -0.40f));
            } else {
                drawable.rotate(rotation, piece.offset + size / 2.0f);
            }
        }
        drawable.translate(worldPosition);
        if (auto result = renderCallback.add_drawable(std::move(drawable), RENDER_LAYER_PLANT);
            !result)
            return std::unexpected(std::move(result.error()));
    }

    return {};
}

std::expected<void, StarException> Plant::read_pieces_(ByteArray const& pieces) {
    // An empty field means no update; a serialized empty list clears the plant.
    if (pieces.empty())
        return {};

    List<PlantPiece> decoded;
    DataStreamReader ds(pieces.span());
    auto read =
        ds.read_container(decoded,
                          [](DataStream& stream,
                             PlantPiece& piece) -> std::expected<void, StarException> {
                              if (auto result = stream.read(piece.image); !result)
                                  return std::unexpected(std::move(result.error()));
                              if (auto result = stream.read(piece.offset[0]); !result)
                                  return std::unexpected(std::move(result.error()));
                              if (auto result = stream.read(piece.offset[1]); !result)
                                  return std::unexpected(std::move(result.error()));
                              if (auto result = stream.read(piece.rotationType); !result)
                                  return std::unexpected(std::move(result.error()));
                              if (auto result = stream.read(piece.rotationOffset); !result)
                                  return std::unexpected(std::move(result.error()));
                              if (auto result = stream.read(piece.structuralSegment); !result)
                                  return std::unexpected(std::move(result.error()));
                              if (auto result = stream.read(piece.kind); !result)
                                  return std::unexpected(std::move(result.error()));
                              if (auto result = stream.read(piece.segmentIdx); !result)
                                  return std::unexpected(std::move(result.error()));
                              return stream.read(piece.flip);
                          });
    if (!read)
        return std::unexpected(std::move(read.error()));
    return replace_pieces_(std::move(decoded));
}

std::expected<ByteArray, StarException> Plant::write_pieces_() const {
    return DataStreamBuffer::
        serialize_container(pieces_,
                            [](DataStream& stream,
                               PlantPiece const& piece) -> std::expected<void, StarException> {
                                if (auto result = stream.write(piece.image); !result)
                                    return std::unexpected(std::move(result.error()));
                                if (auto result = stream.write(piece.offset[0]); !result)
                                    return std::unexpected(std::move(result.error()));
                                if (auto result = stream.write(piece.offset[1]); !result)
                                    return std::unexpected(std::move(result.error()));
                                if (auto result = stream.write(piece.rotationType); !result)
                                    return std::unexpected(std::move(result.error()));
                                if (auto result = stream.write(piece.rotationOffset); !result)
                                    return std::unexpected(std::move(result.error()));
                                if (auto result = stream.write(piece.structuralSegment); !result)
                                    return std::unexpected(std::move(result.error()));
                                if (auto result = stream.write(piece.kind); !result)
                                    return std::unexpected(std::move(result.error()));
                                if (auto result = stream.write(piece.segmentIdx); !result)
                                    return std::unexpected(std::move(result.error()));
                                return stream.write(piece.flip);
                            });
}

std::expected<void, StarException> Plant::read_pieces_from_json_(Json const& pieces) {
    auto decoded =
        json_to_list<PlantPiece>(pieces,
                                 [](Json const& value) -> std::expected<PlantPiece, StarException> {
                                     PlantPiece piece;
                                     auto image = value.get<String>("image");
                                     if (!image)
                                         return std::unexpected(std::move(image.error()));
                                     piece.image = std::move(*image);
                                     auto offset = value.get("offset");
                                     if (!offset)
                                         return std::unexpected(std::move(offset.error()));
                                     auto position = offset->as<Vec2F>();
                                     if (!position)
                                         return std::unexpected(std::move(position.error()));
                                     piece.offset = *position;
                                     auto rotationName = value.get<String>("rotationType");
                                     if (!rotationName)
                                         return std::unexpected(std::move(rotationName.error()));
                                     auto rotationType =
                                         enum_value<ROTATION_TYPE_NAMES>(*rotationName);
                                     if (!rotationType)
                                         return std::unexpected(std::move(rotationType.error()));
                                     piece.rotationType = *rotationType;
                                     auto rotationOffset = value.get<float>("rotationOffset");
                                     if (!rotationOffset)
                                         return std::unexpected(std::move(rotationOffset.error()));
                                     piece.rotationOffset = *rotationOffset;
                                     auto structuralSegment = value.get<bool>("structuralSegment");
                                     if (!structuralSegment)
                                         return std::unexpected(
                                             std::move(structuralSegment.error()));
                                     piece.structuralSegment = *structuralSegment;
                                     auto kind = value.get<std::int64_t>("kind");
                                     if (!kind)
                                         return std::unexpected(std::move(kind.error()));
                                     piece.kind = static_cast<PlantPieceKind>(*kind);
                                     auto segmentIdx = value.get<std::int64_t>("segmentIdx");
                                     if (!segmentIdx)
                                         return std::unexpected(std::move(segmentIdx.error()));
                                     piece.segmentIdx = *segmentIdx;
                                     auto flip = value.get<bool>("flip");
                                     if (!flip)
                                         return std::unexpected(std::move(flip.error()));
                                     piece.flip = *flip;
                                     return piece;
                                 });
    if (!decoded)
        return std::unexpected(std::move(decoded.error()));
    return replace_pieces_(std::move(*decoded));
}

std::expected<Json, StarException> Plant::write_pieces_to_json_() const {
    return json_from_list<PlantPiece>(pieces_,
                                      [](PlantPiece const& piece)
                                          -> std::expected<Json, StarException> {
                                          auto rotationName =
                                              enum_name<ROTATION_TYPE_NAMES>(piece.rotationType);
                                          if (!rotationName)
                                              return std::unexpected(
                                                  std::move(rotationName.error()));
                                          return JsonObject{
                                              {"image", piece.image},
                                              {"offset", json_from_vec2f(piece.offset)},
                                              {"rotationType", *rotationName},
                                              {"rotationOffset", piece.rotationOffset},
                                              {"structuralSegment", piece.structuralSegment},
                                              {"kind", piece.kind},
                                              {"segmentIdx", piece.segmentIdx},
                                              {"flip", piece.flip},
                                          };
                                      });
}

std::expected<void, StarException> Plant::setup_net_states_() {
    if (auto result = netGroup_.add_net_element(*tileDamageStatus_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = netGroup_.add_net_element(piecesNetState_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = netGroup_.add_net_element(tileDamageXNetState_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = netGroup_.add_net_element(tileDamageYNetState_); !result)
        return std::unexpected(std::move(result.error()));
    if (auto result = netGroup_.add_net_element(tileDamageEventNetState_); !result)
        return std::unexpected(std::move(result.error()));
    netGroup_.set_needs_store_callback([this]() { return store_net_states_(); });
    netGroup_.set_needs_load_callback([this](bool) { return load_net_states_(); });
    return {};
}

std::expected<void, StarException> Plant::load_net_states_() {
    // Retain the application request when parsing or asset lookup fails.
    piecesUpdatePending_ |= piecesNetState_.pull_updated();
    if (piecesUpdatePending_) {
        if (auto read = read_pieces_(piecesNetState_.get()); !read)
            return std::unexpected(std::move(read.error()));
        piecesUpdatePending_ = false;
    }

    tileDamageX_ = tileDamageXNetState_.get();
    tileDamageY_ = tileDamageYNetState_.get();
    if (tileDamageEventNetState_.pull_occurred()) {
        tileDamageEvent_ = true;
        tileDamageEventTrigger_ = true;
    }
    return {};
}

std::expected<void, StarException> Plant::store_net_states_() {
    if (piecesUpdated_) {
        auto pieces = write_pieces_();
        if (!pieces)
            return std::unexpected(std::move(pieces.error()));
        if (piecesNetState_.get() != *pieces)
            piecesNetState_.push(std::move(*pieces));
        piecesUpdated_ = false;
    }
    tileDamageXNetState_.set(tileDamageX_);
    tileDamageYNetState_.set(tileDamageY_);
    if (tileDamageEventTrigger_) {
        tileDamageEventTrigger_ = false;
        tileDamageEventNetState_.trigger();
    }
    return {};
}

std::expected<bool, StarException> Plant::damage_tiles(List<Vec2I> const& positions,
                                                       Vec2F const& sourcePosition,
                                                       TileDamage const& tileDamage) {
    if (positions.empty())
        return std::unexpected(PlantException("Cannot damage a plant without a hit position"));

    auto currentWorld = world();
    if (!currentWorld)
        return std::unexpected(std::move(currentWorld.error()));
    if (pendingFall_) {
        if (auto resumed = resume_felling_(currentWorld->get()); !resumed)
            return std::unexpected(std::move(resumed.error()));
        return true;
    }

    auto geometry = currentWorld->get().geometry();
    auto position = base_damage_position_(positions, geometry);
    auto displacement = geometry.diff(position, tilePosition_);
    tileDamageStatus_->damage(tileDamageParameters_, tileDamage);
    tileDamageX_ = displacement[0];
    tileDamageY_ = displacement[1];
    tileDamageEvent_ = true;
    tileDamageEventTrigger_ = true;

    if (!tileDamageStatus_->dead())
        return false;
    if (fallsWhenDead_) {
        tileDamageStatus_->reset();
        if (auto fallen = break_at_position_(currentWorld->get(), position, sourcePosition);
            !fallen)
            return std::unexpected(std::move(fallen.error()));
    } else {
        broken_ = true;
    }
    return true;
}

std::expected<void, StarException> Plant::break_at_position_(World& world, Vec2I const& position,
                                                             Vec2F const& sourcePosition) {
    auto internalPosition = world.geometry().diff(position, tilePosition_);
    auto cut = pieces_.size();
    auto lastStructural = cut;
    for (std::size_t i = 0; i < pieces_.size(); ++i) {
        auto const& piece = pieces_[i];
        if (!piece.structuralSegment)
            continue;
        lastStructural = i;
        if ((cut == pieces_.size() || piece.segmentIdx < pieces_[cut].segmentIdx) &&
            piece.spaces.contains(internalPosition))
            cut = i;
    }
    if (cut == pieces_.size())
        cut = lastStructural;
    if (cut == pieces_.size())
        return {};

    auto const& cutPiece = pieces_[cut];
    Vec2F breakPoint = Vec2F(position) - Vec2F(tilePosition_);
    if (!cutPiece.spaces.empty()) {
        RectF bounds = RectF::null();
        for (auto const& space : cutPiece.spaces) {
            bounds.combine(Vec2F(space));
            bounds.combine(Vec2F(space) + Vec2F(1, 1));
        }
        breakPoint[0] = (bounds.max()[0] + bounds.min()[0]) / 2.0f;
        breakPoint[1] = ceiling_ ? bounds.max()[1] : bounds.min()[1];
    }

    auto plantDescription = description();
    if (!plantDescription)
        return std::unexpected(std::move(plantDescription.error()));
    auto random = root().random().uniform_float(-0.3f, 0.3f);
    if (!random)
        return std::unexpected(std::move(random.error()));

    PendingFall pending;
    pending.breakPoint = breakPoint;
    pending.worldBreakPoint = breakPoint + Vec2F(tilePosition_);
    pending.fallVector = (pending.worldBreakPoint - sourcePosition).normalized();
    pending.description = std::move(*plantDescription);
    pending.random = *random;

    // Count groups in first-encounter order, then fill their contiguous slots
    // in original piece order. Publication consumes the groups from the back.
    auto cutSegment = cutPiece.segmentIdx;
    HashMap<int, std::size_t> groups;
    for (auto const& piece : pieces_) {
        if (piece.segmentIdx < cutSegment)
            continue;
        auto [group, inserted] = groups.try_emplace(piece.segmentIdx, groups.size());
        if (inserted)
            pending.segmentEnds.push_back(0);
        ++pending.segmentEnds[group->second];
    }
    std::partial_sum(pending.segmentEnds.begin(), pending.segmentEnds.end(),
                     pending.segmentEnds.begin());
    pending.indices.resize(pending.segmentEnds.back());
    for (auto& cursor : groups.value_view())
        cursor = cursor == 0 ? 0 : pending.segmentEnds[cursor - 1];

    pending.slots.resize(pieces_.size(), PendingFall::NO_SLOT);
    for (std::size_t i = 0; i < pieces_.size(); ++i) {
        auto segment = pieces_[i].segmentIdx;
        if (segment >= cutSegment) {
            auto slot = groups.find(segment)->second++;
            pending.slots[i] = slot;
            pending.indices[slot] = i;
        }
    }
    auto published = publish_fall_(world, pending);
    if (!published)
        pendingFall_ = std::make_unique<PendingFall>(std::move(pending));
    return published;
}

std::expected<void, StarException> Plant::resume_felling_(World& world) {
    auto published = publish_fall_(world, *pendingFall_);
    if (published)
        pendingFall_.reset();
    return published;
}

std::expected<void, StarException> Plant::publish_fall_(World& world, PendingFall& pending) {
    auto publish = [&]() -> std::expected<void, StarException> {
        while (!pending.segmentEnds.empty()) {
            if (!pending.unpublishedDrop) {
                auto groupCount = pending.segmentEnds.size();
                auto begin = groupCount == 1 ? 0 : pending.segmentEnds[groupCount - 2];
                auto end = pending.segmentEnds.back();
                auto segment = std::span(pending.indices).subspan(begin, end - begin);
                auto drop =
                    PlantDrop::create_segment_(root(), pieces_, segment, pending.breakPoint,
                                               pending.worldBreakPoint, pending.fallVector,
                                               pending.description, ceiling_, stemDropConfig_,
                                               foliageDropConfig_, saplingDropConfig_,
                                               pending.first, pending.random);
                if (!drop)
                    return std::unexpected(std::move(drop.error()));
                pending.unpublishedDrop = std::move(*drop);
                pending.unpublishedDrop->definition_ = definition_;
            }
            if (auto added = world.add_entity(pending.unpublishedDrop); !added)
                return added;
            pending.unpublishedDrop.reset();
            pending.segmentEnds.pop_back();
            pending.first = false;
        }
        return {};
    };
    auto result = publish();

    // Remove exactly the published suffix of the grouped indices, even on an
    // error. Compact standing wood once, preserving both orders for a retry.
    auto remaining = pending.segmentEnds.empty() ? 0 : pending.segmentEnds.back();
    if (remaining != pending.indices.size()) {
        std::size_t kept = 0;
        for (std::size_t i = 0; i < pieces_.size(); ++i) {
            auto slot = pending.slots[i];
            if (slot != PendingFall::NO_SLOT) {
                if (slot >= remaining)
                    continue;
                pending.indices[slot] = kept;
            }
            if (kept != i) {
                pieces_[kept] = std::move(pieces_[i]);
                pending.slots[kept] = slot;
            }
            ++kept;
        }
        pieces_.resize(kept);
        pending.slots.resize(kept);
        pending.indices.resize(remaining);
        commit_piece_geometry_(derive_piece_geometry_(pieces_));
        piecesUpdated_ = true;
    }

    return result;
}

Vec2I Plant::base_damage_position_(List<Vec2I> const& positions,
                                   WorldGeometry const& geometry) const {
    auto result = positions.front();
    if (positions.size() == 1)
        return result;

    // Retain the original piece/space iteration order. At equal Y the ceiling
    // chooses the first match, while a floor plant chooses the last match.
    HashMap<Vec2U, std::size_t> hits;
    hits.reserve(positions.size());
    for (std::size_t i = 0; i < positions.size(); ++i) {
        auto index = geometry.index(positions[i]);
        if (ceiling_)
            hits.try_emplace(index, i);
        else
            hits.insert_or_assign(index, i);
    }
    for (auto const& piece : pieces_) {
        if (!piece.structuralSegment)
            continue;
        for (auto const& space : piece.spaces) {
            auto hit = hits.find(geometry.index(tilePosition_ + space));
            if (hit == hits.end())
                continue;
            auto const& position = positions[hit->second];
            if ((result[1] < position[1]) == ceiling_)
                result = position;
        }
    }
    return result;
}

}  // namespace Star
