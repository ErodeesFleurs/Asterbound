import star.output_proxy;
import star.json;
import star.id_map;
import star.thread;
import star.game_types;
import star.lexical_cast;
import star.random;
import star.casting;
import star.strong_typedef;
import star.rpc_promise;
import star.logging;
import star.audio;
import star.event_isolation;
import star.list;
import star.map;
import star.set;
import star.vector;
import star.bi_map;
import star.color;
import star.string;
import star.data_stream;
import star.image_processing;
import star.hash;
import star.string_view;
import star.directives;
import star.asset_path;
import star.time;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.listener;
import std;
import star.format;

import star.asset_source;
import star.assets;
import star.root_base;
import star.configuration;
import star.root;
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
import star.mixer;
import star.drawable;
import star.entity_rendering_types;
import star.animation;
import star.particle;

import star.light_source;
import star.entity_rendering;

import star.songbook;

import star.matrix3;
import star.math_common;
import star.algorithm;
import star.unicode;
namespace Star {

namespace {

// The larger value comes first. Unsigned subtraction covers the entire epoch range.
std::uint64_t elapsed_milliseconds(std::int64_t later, std::int64_t earlier) noexcept {
    return static_cast<std::uint64_t>(later) - static_cast<std::uint64_t>(earlier);
}

}  // namespace

SongbookSynchronization::TimeSource::TimeSource(std::int64_t epoch, std::int64_t now,
                                                std::optional<std::int64_t> wireEpoch)
    : epoch(epoch),
      keepalive_(now),
      wireEpoch_(wireEpoch) {}

void SongbookSynchronization::TimeSource::heartbeat(std::int64_t now) noexcept {
    keepalive_.store(now, std::memory_order_relaxed);
}

std::int64_t SongbookSynchronization::TimeSource::wire_epoch_for(std::int64_t proposed) {
    std::lock_guard lock(wireMutex_);
    if (!wireEpoch_)
        wireEpoch_ = proposed;
    return *wireEpoch_;
}

bool SongbookSynchronization::TimeSource::expired_(std::int64_t now) const noexcept {
    auto keepalive = keepalive_.load(std::memory_order_relaxed);
    return now > keepalive && elapsed_milliseconds(now, keepalive) > 5000;
}

bool SongbookSynchronization::TimeSource::match_wire_epoch_(std::int64_t wireEpoch,
                                                            std::int64_t translatedEpoch) {
    std::lock_guard lock(wireMutex_);
    if (wireEpoch_)
        return *wireEpoch_ == wireEpoch;

    // Converting a remote world timestamp back to wall milliseconds can round by one.
    if (elapsed_milliseconds(std::max(epoch, translatedEpoch), std::min(epoch, translatedEpoch)) >
        1)
        return false;
    wireEpoch_ = wireEpoch;
    return true;
}

std::shared_ptr<SongbookSynchronization::TimeSource>
SongbookSynchronization::acquire(String const& band, std::int64_t epoch, std::int64_t now) {
    std::lock_guard lock(mutex_);
    prune_(now);
    auto& clocks = bands_.try_emplace(band).first->second;
    if (clocks.namedLocal && !clocks.namedLocal->expired_(now))
        return clocks.namedLocal;
    if (auto anonymous = clocks.anonymousLocal.lock(); anonymous && !anonymous->expired_(now))
        return anonymous;
    if (clocks.preferredRemote && !(*clocks.preferredRemote)->second->expired_(now))
        return (*clocks.preferredRemote)->second;

    clocks.namedLocal = std::make_shared<TimeSource>(epoch, now, std::nullopt);
    clocks.anonymousLocal.reset();
    return clocks.namedLocal;
}

std::shared_ptr<SongbookSynchronization::TimeSource>
SongbookSynchronization::acquire_anonymous(String const& label, std::int64_t epoch,
                                           std::int64_t now) {
    std::lock_guard lock(mutex_);
    prune_(now);
    auto source = std::make_shared<TimeSource>(epoch, now, std::nullopt);
    auto& clocks = bands_.try_emplace(label).first->second;
    clocks.namedLocal.reset();
    clocks.anonymousLocal = source;
    return source;
}

std::shared_ptr<SongbookSynchronization::TimeSource>
SongbookSynchronization::acquire_remote(String const& band, std::int64_t wireEpoch,
                                        std::int64_t epoch, std::int64_t now) {
    std::lock_guard lock(mutex_);
    prune_(now);
    auto& clocks = bands_.try_emplace(band).first->second;
    auto found = clocks.remote.lower_bound(wireEpoch);
    if (found != clocks.remote.end() && found->first == wireEpoch &&
        !found->second->expired_(now)) {
        if (!clocks.preferredRemote || (*clocks.preferredRemote)->second->expired_(now))
            clocks.preferredRemote = found;
        return found->second;
    }
    if (clocks.namedLocal && !clocks.namedLocal->expired_(now) &&
        clocks.namedLocal->match_wire_epoch_(wireEpoch, epoch))
        return clocks.namedLocal;
    if (auto anonymous = clocks.anonymousLocal.lock();
        anonymous && !anonymous->expired_(now) && anonymous->match_wire_epoch_(wireEpoch, epoch))
        return anonymous;

    // A new published epoch gets its own timeline. Peers still using an older
    // epoch can rejoin it by wire identity without changing the named default.
    auto source = std::make_shared<TimeSource>(epoch, now, wireEpoch);
    if (found != clocks.remote.end() && found->first == wireEpoch)
        found->second = source;
    else
        found = clocks.remote.emplace_hint(found, wireEpoch, source);
    clocks.preferredRemote = found;
    return source;
}

void SongbookSynchronization::prune_(std::int64_t now) {
    if (sweepBand_ == bands_.end())
        sweepBand_ = bands_.begin();

    // Sweep incrementally on acquisition, never in the playback heartbeat.
    for (int remaining = 8; remaining != 0 && sweepBand_ != bands_.end(); --remaining) {
        auto& clocks = sweepBand_->second;
        if (!sweepRemote_) {
            if (clocks.namedLocal && clocks.namedLocal->expired_(now))
                clocks.namedLocal.reset();
            if (auto anonymous = clocks.anonymousLocal.lock();
                !anonymous || anonymous->expired_(now))
                clocks.anonymousLocal.reset();
            sweepRemote_ = clocks.remote.begin();
        } else if (*sweepRemote_ != clocks.remote.end()) {
            auto clock = (*sweepRemote_)++;
            if (clock->second->expired_(now)) {
                if (clocks.preferredRemote && *clocks.preferredRemote == clock)
                    clocks.preferredRemote.reset();
                clocks.remote.erase(clock);
            }
        }

        if (*sweepRemote_ == clocks.remote.end()) {
            sweepRemote_.reset();
            if (!clocks.namedLocal && clocks.anonymousLocal.expired() && clocks.remote.empty())
                sweepBand_ = bands_.erase(sweepBand_);
            else
                ++sweepBand_;
        }
    }
}

Songbook::Songbook(ConstructionKey, Root& root, String const& species)
    : root_(root),
      synchronization_(root.songbook_synchronization()),
      species_(species) {}

std::expected<std::shared_ptr<Songbook>, StarException> Songbook::create(Root& root,
                                                                         String const& species) {
    auto songbook = std::make_shared<Songbook>(ConstructionKey{}, root, species);
    // Legacy wire order; NPCs additionally gate the group at version 6.
    for (auto element :
         std::initializer_list<std::reference_wrapper<NetElement>>{songbook->songNetState_,
                                                                   songbook
                                                                       ->timeSourceEpochNetState_,
                                                                   songbook->timeSourceNetState_,
                                                                   songbook->activeNetState_,
                                                                   songbook->instrumentNetState_}) {
        auto added = songbook->add_net_element(element);
        if (!added)
            return std::unexpected(std::move(added.error()));
    }
    return songbook;
}

Songbook::~Songbook() {
    stop();
}

std::expected<std::reference_wrapper<Songbook::NoteMapping const>, StarException>
Songbook::note_mapping_(String const& instrument, String const& species, int note) {
    if (noteMapping_.empty()) {
        auto assets = root_.assets();
        if (!assets)
            return std::unexpected(std::move(assets.error()));
        auto tuning =
            (*assets)->json(Star::format("/sfx/instruments/{}/tuning.config", instrument));
        if (!tuning)
            return std::unexpected(std::move(tuning.error()));
        auto mapping =
            tuning->get("mapping").and_then([](Json const& value) { return value.object_ptr(); });
        if (!mapping)
            return std::unexpected(std::move(mapping.error()));
        auto fallbackFadeout = tuning->get<double>("fadeout");
        if (!fallbackFadeout)
            return std::unexpected(std::move(fallbackFadeout.error()));

        auto validFadeout = [](double fadeout) {
            return is_finite(fadeout) && fadeout >= 0 && fadeout * 1000.0 < 0x1p63;
        };
        if (!validFadeout(*fallbackFadeout))
            return std::unexpected(
                StarException::format("Invalid fallback fadeout for instrument '{}'", instrument));

        Map<int, NoteMapping> noteMap;
        for (auto const& [key, entry] : **mapping) {
            auto pitch = lexical_cast<int>(key);
            if (!pitch)
                return std::unexpected(std::move(pitch.error()));
            auto frequency = entry.get<double>("f");
            if (!frequency)
                return std::unexpected(std::move(frequency.error()));
            if (!is_finite(*frequency) || *frequency <= 0)
                return std::unexpected(
                    StarException::format("Invalid frequency for instrument '{}' note {}",
                                          instrument, *pitch));
            auto fadeout = entry.get<double>("fadeOut", *fallbackFadeout);
            if (!fadeout)
                return std::unexpected(std::move(fadeout.error()));
            if (!validFadeout(*fadeout))
                return std::unexpected(
                    StarException::format("Invalid fadeout for instrument '{}' note {}", instrument,
                                          *pitch));

            List<String> files;
            auto addFile = [&](String file) -> std::expected<void, StarException> {
                if (file.utf8().find("$instrument$") != std::string::npos) {
                    auto replaced = file.replace("$instrument$", instrument);
                    if (!replaced)
                        return std::unexpected(std::move(replaced.error()));
                    file = std::move(*replaced);
                }
                if (file.utf8().find("$species$") != std::string::npos) {
                    auto replaced = file.replace("$species$", species);
                    if (!replaced)
                        return std::unexpected(std::move(replaced.error()));
                    file = std::move(*replaced);
                }
                files.push_back(std::move(file));
                return {};
            };
            auto hasFile = entry.contains("file");
            if (!hasFile)
                return std::unexpected(std::move(hasFile.error()));
            if (*hasFile) {
                auto file = entry.get<String>("file", "");
                if (!file)
                    return std::unexpected(std::move(file.error()));
                if (auto added = addFile(std::move(*file)); !added)
                    return std::unexpected(std::move(added.error()));
            } else {
                auto hasFiles = entry.contains("files");
                if (!hasFiles)
                    return std::unexpected(std::move(hasFiles.error()));
                if (*hasFiles) {
                    auto entries = entry.get("files").and_then(
                        [](Json const& value) { return value.array_ptr(); });
                    if (!entries)
                        return std::unexpected(std::move(entries.error()));
                    files.reserve((*entries)->size());
                    for (auto const& fileEntry : **entries) {
                        auto file = fileEntry.as<String>();
                        if (!file)
                            return std::unexpected(std::move(file.error()));
                        if (auto added = addFile(std::move(*file)); !added)
                            return std::unexpected(std::move(added.error()));
                    }
                }
            }
            auto bank =
                files.empty() ? nullptr : std::make_shared<List<String> const>(std::move(files));
            noteMap.insert_or_assign(*pitch, NoteMapping{.sampleBank = std::move(bank),
                                                         .frequency = *frequency,
                                                         .fadeout = *fadeout});
        }

        // Only explicitly mapped pitches are playable. An entry without its own
        // samples inherits from the nearest lower entry that names a sample bank.
        std::optional<std::reference_wrapper<NoteMapping const>> base;
        for (auto& [key, entry] : noteMap) {
            if (entry.sampleBank) {
                base = std::cref(entry);
            } else if (base) {
                auto ratio = entry.frequency / base->get().frequency;
                if (!is_finite(ratio) || ratio < std::numeric_limits<float>::denorm_min() ||
                    ratio > std::numeric_limits<float>::max())
                    return std::unexpected(
                        StarException::format("Invalid pitch ratio for instrument '{}' note {}",
                                              instrument, key));
                entry.sampleBank = base->get().sampleBank;
                entry.velocity = ratio;
            }
        }
        noteMapping_ = std::move(noteMap);
    }

    auto mapping = noteMapping_.find(note);
    if (mapping == noteMapping_.end() || !mapping->second.sampleBank)
        return std::unexpected(
            StarException::format("No sample mapping for instrument '{}' note {}", instrument,
                                  note));
    return std::cref(mapping->second);
}

std::expected<void, StarException> Songbook::update(EntityMode mode, World& world) {
    return update_(mode, world, std::nullopt);
}

std::expected<void, StarException> Songbook::update_(EntityMode mode, World& world,
                                                     std::optional<std::int64_t> clockMs) {
    serverMode_ = world.is_server();
    if (serverMode_ || (state_ == PlaybackState::Idle && mode != EntityMode::Master))
        return {};

    auto nowMs = clockMs ? *clockMs : time::milliseconds_since_epoch();
    // A master can publish play() between ticks. Replicas need the world clock
    // only when translating a new epoch.
    if (mode == EntityMode::Master || pendingWireEpoch_) {
        double const offset = world.epoch_time() * 1000.0 - static_cast<double>(nowMs);
        if (!is_finite(offset) || offset < -0x1p63 || offset >= 0x1p63)
            return std::unexpected(StarException("Songbook world clock is out of range"));
        clockOffset_ = static_cast<std::int64_t>(offset);
    }
    if (state_ == PlaybackState::Idle)
        return {};
    if (pendingWireEpoch_) {
        auto const epoch = *pendingWireEpoch_;
        if ((clockOffset_ > 0 && epoch < std::numeric_limits<std::int64_t>::min() + clockOffset_) ||
            (clockOffset_ < 0 && epoch > std::numeric_limits<std::int64_t>::max() + clockOffset_)) {
            stop();
            return std::unexpected(StarException("Songbook network epoch is out of range"));
        }
        timeSourceInstance_ =
            synchronization_.acquire_remote(timeSource_, epoch, epoch - clockOffset_, nowMs);
        pendingWireEpoch_.reset();
    }
    if (state_ == PlaybackState::Pending) {
        auto parsed = song_.get("abc")
                          .and_then([](Json const& field) { return field.string_ptr(); })
                          .and_then([&](std::shared_ptr<String const> const& abc) {
                              return parse_abc_(*abc);
                          });
        if (!parsed) {
            stop();
            return root_.logger().error_exception("Failed to handle abc",
                                                  ExceptionDiagnostic(parsed.error()));
        }
        track_ = std::move(*parsed);
        state_ = PlaybackState::Playing;
        // Compiling a cold or long score can span the scheduling window.
        if (!clockMs)
            nowMs = time::milliseconds_since_epoch();
    }
    if (mode == EntityMode::Master && --activeCooldown_ <= 0) {
        stop();
        return {};
    }
    return playback_(nowMs);
}

std::expected<std::shared_ptr<AudioInstance>, StarException>
Songbook::create_note_audio_(Assets const& assets, String const& file) {
    constexpr std::size_t CLIP_LIMIT = 32;
    constexpr std::size_t BYTE_LIMIT = 16 * 1024 * 1024;
    auto cached = sampleCache_.find(file);
    if (cached != sampleCache_.end()) {
        sampleCache_.move_to_back(cached);
        if (!cached->second.audio)
            return {};
        return AudioInstance::create(*cached->second.audio);
    }

    auto remember = [&](std::shared_ptr<Audio const> audio, std::size_t bytes) {
        while (sampleCache_.size() == CLIP_LIMIT || sampleBytes_ > BYTE_LIMIT - bytes) {
            auto oldest = sampleCache_.begin();
            sampleBytes_ -= oldest->second.bytes;
            sampleCache_.erase(oldest);
        }
        sampleCache_.try_emplace(file, CachedSample{std::move(audio), bytes});
        sampleBytes_ += bytes;
    };
    auto reject = [&](StarException error)
        -> std::expected<std::shared_ptr<AudioInstance>, StarException> {
        auto skipped = recover_event_error(root_.logger(), "Skipping instrument sample",
                                           std::move(error).with_context(file.utf8()));
        if (!skipped)
            return std::unexpected(std::move(skipped.error()));
        // Negative entries share the same bounded cache and reload epoch.
        remember({}, 0);
        return {};
    };
    auto sample = assets.audio(file);
    if (!sample)
        return reject(std::move(sample.error()));
    std::optional<Audio> decoded;
    if ((*sample)->compressed()) {
        auto copy = (*sample)->uncompressed_copy();
        if (!copy)
            return reject(std::move(copy.error()));
        decoded.emplace(std::move(*copy));
    }

    auto const& pcm = decoded ? *decoded : **sample;
    auto instance = AudioInstance::create(pcm);
    if (!instance)
        return reject(std::move(instance.error()));
    if (auto bytes = pcm.pcm_storage_bytes(); bytes && *bytes <= BYTE_LIMIT)
        remember(decoded ? std::make_shared<Audio>(std::move(*decoded)) : std::move(*sample), *bytes);
    return instance;
}

double Songbook::seconds_since_epoch_(std::int64_t nowMs, std::int64_t epoch) noexcept {
    if (nowMs >= epoch)
        return static_cast<double>(elapsed_milliseconds(nowMs, epoch)) / 1000.0;
    return -static_cast<double>(elapsed_milliseconds(epoch, nowMs)) / 1000.0;
}

std::expected<void, StarException> Songbook::playback_(std::int64_t nowMs) {
    if (nextNote_ == track_.size() && heldNotes_.empty() && pendingAudio_.empty()) {
        stop();
        return {};
    }
    auto const epoch = timeSourceInstance_->epoch;
    timeSourceInstance_->heartbeat(nowMs);
    auto const now = seconds_since_epoch_(nowMs, epoch);
    heldNotes_.filter([this](HeldNote const& note) {
        if (note.audio->finished())
            return false;
        note.audio->set_position(position_);
        return true;
    });

    std::shared_ptr<Assets const> assets;
    while (nextNote_ < track_.size()) {
        auto const& note = track_[nextNote_];
        if (note.timecode > now + 0.5)
            break;
        if (now - note.timecode > 1.0) {
            ++nextNote_;
            continue;
        }

        auto offset = note.timecode * 1000.0;
        auto duration = note.duration * 1000.0;
        auto fadeout = note.fadeout * 1000.0;
        auto finite = classify_finite(offset, duration, fadeout);
        if (!finite[0] || offset < -0x1p63 || offset >= 0x1p63 || !finite[1] || duration < 0 ||
            duration >= 0x1p63 || !finite[2] || fadeout < 0 || fadeout >= 0x1p63) {
            ++nextNote_;
            return std::unexpected(StarException("Songbook note is outside the mixer clock range"));
        }
        auto offsetMs = static_cast<std::int64_t>(offset);
        auto durationMs = static_cast<std::int64_t>(duration);
        constexpr auto MIN_CLOCK = std::numeric_limits<std::int64_t>::min();
        constexpr auto MAX_CLOCK = std::numeric_limits<std::int64_t>::max();
        if ((offsetMs >= 0 && epoch > MAX_CLOCK - offsetMs) ||
            (offsetMs < 0 && epoch < MIN_CLOCK - offsetMs)) {
            ++nextNote_;
            return std::unexpected(StarException("Songbook note start overflows the mixer clock"));
        }
        auto start = epoch + offsetMs;
        if (start > MAX_CLOCK - durationMs) {
            ++nextNote_;
            return std::unexpected(StarException("Songbook note stop overflows the mixer clock"));
        }

        if (!assets) {
            auto loaded = root_.assets();
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            assets = std::move(*loaded);
            auto assetEpoch = assets->reload_epoch();
            if (sampleEpoch_ != assetEpoch || sampleAssets_.owner_before(assets) ||
                assets.owner_before(sampleAssets_)) {
                sampleCache_.clear();
                sampleBytes_ = 0;
                sampleAssets_ = assets;
                sampleEpoch_ = assetEpoch;
            }
        }
        auto audio = create_note_audio_(*assets, note.file);
        if (!audio)
            return std::unexpected(std::move(audio.error()));
        if (!*audio) {
            ++nextNote_;
            continue;
        }
        (*audio)->set_mixer_group(MixerGroup::Instruments);
        (*audio)->set_pitch_multiplier(static_cast<float>(note.velocity));
        (*audio)->set_clock_start(start);
        (*audio)->set_clock_stop(start + durationMs, static_cast<std::int64_t>(fadeout));
        (*audio)->set_position(position_);

        heldNotes_.push_back(HeldNote{*audio, note.timecode, note.timecode + note.duration});
        pendingAudio_.push_back(std::move(*audio));
        ++nextNote_;
    }
    return {};
}

std::expected<void, StarException> Songbook::collect_render_events(RenderCallback& renderCallback) {
    if (deliveringAudio_ || pendingAudio_.empty())
        return {};

    deliveringAudio_ = true;
    auto reset = make_scope_exit([this] { deliveringAudio_ = false; });
    for (auto remaining = pendingAudio_.size(); remaining != 0; --remaining) {
        // Hold only the current instance across the callback. stop/play/update can
        // replace the queue, but cannot recreate this instance's identity.
        auto audio = pendingAudio_.front();
        auto added = renderCallback.add_audio(audio);
        if (!added)
            return std::unexpected(std::move(added.error()));
        if (pendingAudio_.empty() || pendingAudio_.front() != audio)
            break;
        pendingAudio_.pop_front();
    }
    return {};
}

void Songbook::keep_alive(String const& instrument, Vec2F const& position) {
    if (instrument != instrument_) {
        instrument_ = instrument;
        if (state_ == PlaybackState::Playing) {
            clear_track_();
            state_ = PlaybackState::Pending;
        }
    }
    position_ = position;
    if (active())
        activeCooldown_ = 3;
}

namespace {

template <typename T>
requires(std::same_as<T, int> || std::same_as<T, double>)
std::expected<T, StarException> abc_number(std::string_view text) {
    if (!text.empty()) {
        T value{};
        auto const parsed = std::from_chars(text.data(), text.data() + text.size(), value);
        if (parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size())
            return value;
    }
    return std::unexpected(StarException(Star::format("Invalid ABC number '{}'", text)));
}

std::expected<std::array<int, 2>, StarException> abc_fraction(std::string_view text) {
    auto const separator = text.find('/');
    if (separator == text.npos)
        return std::unexpected(StarException("Invalid ABC fraction"));
    auto numerator = abc_number<int>(text.substr(0, separator));
    if (!numerator)
        return std::unexpected(std::move(numerator.error()));
    auto denominator = abc_number<int>(text.substr(separator + 1));
    if (!denominator)
        return std::unexpected(std::move(denominator.error()));
    if (*denominator == 0)
        return std::unexpected(StarException("ABC fraction has a zero denominator"));
    return std::array{*numerator, *denominator};
}

// The source was validated before scanning. Every non-ASCII codepoint whose
// whitespace status differs from an ignored body character is a field-edge BOM.
std::string_view trim_abc_field(std::string_view text) {
    constexpr std::string_view BOM = "\xef\xbb\xbf";
    while (!text.empty()) {
        if (text.starts_with(BOM))
            text.remove_prefix(BOM.size());
        else if (String::is_space(static_cast<unsigned char>(text.front())))
            text.remove_prefix(1);
        else
            break;
    }
    while (!text.empty()) {
        if (text.ends_with(BOM))
            text.remove_suffix(BOM.size());
        else if (String::is_space(static_cast<unsigned char>(text.back())))
            text.remove_suffix(1);
        else
            break;
    }
    return text;
}

std::size_t abc_codepoint_width(std::string_view text) {
    std::size_t width = 1;
    while (width < text.size() && (static_cast<unsigned char>(text[width]) & 0xc0) == 0x80)
        ++width;
    return width;
}

String canonical_abc_key(std::string_view text, bool normalizeTabs) {
    std::string key;
    key.reserve(text.size());
    for (auto c : text) {
        if (c == ' ' || (normalizeTabs && c == '\t'))
            continue;
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
        key.push_back(c);
    }
    using Replacement = std::pair<std::string_view, std::string_view>;
    for (auto [from, to] : std::array{Replacement{"minor", "m"}, Replacement{"min", "m"},
                                      Replacement{"major", "maj"}}) {
        for (auto at = key.find(from); at != key.npos; at = key.find(from, at + to.size()))
            key.replace(at, from.size(), to);
    }
    return String(std::move(key));
}

// Keep relative event clocks representable in signed milliseconds. Once
// checked, finite base durations and int-bounded multipliers cannot overflow
// floating point in the body; the resulting clocks still need this bound.
bool abc_time_in_range(double seconds) {
    return std::abs(seconds) < 0x1p63 / 1000.0;
}

struct AbcTiming {
    double noteDuration;
    double barDuration;
    int compoundTupletDivisor;
};

std::expected<AbcTiming, StarException> abc_timing(std::string_view meter, std::string_view length,
                                                   std::string_view tempo) {
    if (meter == "C" || meter == "c")
        meter = "4/4";
    else if (meter == "C|" || meter == "c|")
        meter = "2/2";
    auto beats = abc_fraction(meter);
    if (!beats)
        return std::unexpected(std::move(beats.error()));
    auto note = length == "C" || length == "c"
                    ? std::expected<std::array<int, 2>, StarException>(std::array{1, (*beats)[1]})
                    : abc_fraction(length);
    if (!note)
        return std::unexpected(std::move(note.error()));
    auto const split = tempo.find('=');
    auto rate = abc_number<double>(split == tempo.npos ? tempo : tempo.substr(split + 1));
    if (!rate)
        return std::unexpected(std::move(rate.error()));
    if (!is_finite(*rate) || *rate == 0)
        return std::unexpected(StarException("ABC tempo must be finite and nonzero"));
    auto pulse = split == tempo.npos ? note : abc_fraction(tempo.substr(0, split));
    if (!pulse)
        return std::unexpected(std::move(pulse.error()));
    if ((*pulse)[0] == 0)
        return std::unexpected(StarException("ABC tempo has a zero note length"));

    auto const seconds = 60.0 / *rate;
    auto const fullNoteDuration = (*pulse)[1] * seconds / (*pulse)[0];
    AbcTiming timing{(*note)[0] * fullNoteDuration / (*note)[1],
                     (*beats)[0] * fullNoteDuration / (*beats)[1],
                     (*beats)[1] == 8 && ((*beats)[0] == 6 || (*beats)[0] == 9 || (*beats)[0] == 12)
                         ? 3
                         : 2};
    auto const finite = classify_finite(fullNoteDuration, timing.noteDuration, timing.barDuration);
    if (!finite[0] || !finite[1] || !finite[2] || !abc_time_in_range(timing.noteDuration) ||
        !abc_time_in_range(timing.barDuration))
        return std::unexpected(StarException("ABC timing is out of range"));
    return timing;
}

}  // namespace

std::expected<List<Songbook::Note>, StarException> Songbook::parse_abc_(String const& abc) {
    std::string_view remaining = abc.utf8();
    // Do not advance RNG for a song whose UTF-8 is invalid, even in a comment.
    auto validUtf8 = utf8_length(remaining);
    if (!validUtf8)
        return std::unexpected(std::move(validUtf8.error()));
    List<Note> result;

    std::string_view keyField = "c";
    std::string_view meterField = "C";
    std::string_view lengthField = "C";
    std::string_view tempoField = "120";
    std::string_view transposeField = "0";
    bool keyDirty = true;
    bool timingDirty = true;
    std::optional<int> transpose;

    auto setField = [&](std::string_view text) {
        auto const split = text.find(':');
        if (split == text.npos)
            return;
        auto const name = trim_abc_field(text.substr(0, split));
        auto const value = trim_abc_field(text.substr(split + 1));
        if (name == "K" && keyField != value) {
            keyField = value;
            keyDirty = true;
        } else if (name == "M" && meterField != value) {
            meterField = value;
            timingDirty = true;
        } else if (name == "L" && lengthField != value) {
            lengthField = value;
            timingDirty = true;
        } else if (name == "Q" && tempoField != value) {
            tempoField = value;
            timingDirty = true;
        } else if (name == "Transpose" && transposeField != value) {
            transposeField = value;
            transpose.reset();
        }
    };

    std::shared_ptr<JsonObject const> keyConfig;
    auto readKeySignature = [&]() -> std::expected<std::array<int, 7>, StarException> {
        if (!keyConfig) {
            // Borrow one current asset generation for this parse only.
            auto assets = root_.assets();
            if (!assets)
                return std::unexpected(std::move(assets.error()));
            auto keys = (*assets)->json("/songbook.config:keys");
            if (!keys)
                return std::unexpected(std::move(keys.error()));
            auto object = keys->object_ptr();
            if (!object)
                return std::unexpected(std::move(object.error()));
            keyConfig = std::move(*object);
        }

        auto key = canonical_abc_key(keyField, true);
        StringSet aliases;
        for (;;) {
            auto signature = keyConfig->find(key);
            if (signature == keyConfig->end()) {
                auto logged = root_.logger().info("Failed to find key {}, falling back to C", key);
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
                key = "c";
                signature = keyConfig->find(key);
                if (signature == keyConfig->end())
                    return std::unexpected(StarException("ABC fallback key C is missing"));
            }
            if (signature->second.is_type(Json::Type::String)) {
                if (!aliases.add(std::move(key)))
                    return std::unexpected(StarException("ABC key signature alias cycle"));
                auto alias = signature->second.string_ptr();
                if (!alias)
                    return std::unexpected(std::move(alias.error()));
                key = canonical_abc_key((*alias)->utf8(), false);
                continue;
            }

            auto entries = signature->second.array_ptr();
            if (!entries)
                return std::unexpected(std::move(entries.error()));
            std::array<int, 7> mapping{};
            std::size_t i = 0;
            for (auto const& entry : **entries) {
                auto value = entry.as<std::int64_t>();
                if (!value)
                    return std::unexpected(std::move(value.error()));
                if (!std::in_range<int>(*value))
                    return std::unexpected(
                        StarException("ABC key signature accidental is out of range"));
                if (i < mapping.size())
                    mapping[i++] = static_cast<int>(*value);
            }
            if (i != mapping.size())
                return std::unexpected(StarException("ABC key signature needs seven notes"));
            return mapping;
        }
    };

    auto& random = root_.random();
    std::array<int, 7> keySignature{};
    AbcTiming timing{};
    double now = 0;
    double lastBar = 0;
    bool strictlyOrdered = true;
    double lastEventTime = -0x1p63;
    int accidentals = 0;
    bool accidentalSpecified = false;
    Map<int, int> impliedAccidentals;
    Map<int, std::size_t> pendingTies;
    bool grouped = false;
    std::size_t groupStart = 0;
    double groupDuration = 0;
    int tupleCount = 0;
    double tupleFactor = 0;
    bool staccato = false;

    while (!remaining.empty()) {
        auto const end = remaining.find_first_of("\r\n");
        auto line = remaining.substr(0, end);
        remaining.remove_prefix(end == remaining.npos ? remaining.size() : end + 1);
        if (line.empty())
            continue;
        if (line.front() == '%') {
            // Tabs were originally replaced by spaces before testing for the two
            // literal spaces that distinguish extended fields from comments.
            auto fieldSpace = [](char c) { return c == ' ' || c == '\t'; };
            if (line.size() >= 3 && fieldSpace(line[1]) && fieldSpace(line[2]))
                setField(line.substr(3));
            continue;
        }
        line = line.substr(0, line.find('%'));
        auto const fieldWidth = abc_codepoint_width(line);
        if (fieldWidth < line.size() && line[fieldWidth] == ':' && line.front() != '|') {
            setField(line);
            continue;
        }

        if (keyDirty) {
            auto mapping = readKeySignature();
            if (!mapping)
                return std::unexpected(std::move(mapping.error()));
            keySignature = *mapping;
            keyDirty = false;
        }
        if (timingDirty) {
            auto updated = abc_timing(meterField, lengthField, tempoField);
            if (!updated)
                return std::unexpected(std::move(updated.error()));
            timing = *updated;
            timingDirty = false;
        }

        std::size_t cursor = 0;
        auto peek = [&] { return cursor == line.size() ? '\0' : line[cursor]; };
        auto readDigits = [&] {
            auto const start = cursor;
            while (String::is_ascii_number(peek()))
                ++cursor;
            return abc_number<int>(line.substr(start, cursor - start));
        };
        auto readDuration = [&]() -> std::expected<double, StarException> {
            double duration = 1;
            if (String::is_ascii_number(peek())) {
                auto multiplier = readDigits();
                if (!multiplier)
                    return std::unexpected(std::move(multiplier.error()));
                duration = *multiplier;
            }
            if (peek() == '/') {
                ++cursor;
                int divisor = 2;
                if (String::is_ascii_number(peek())) {
                    auto parsed = readDigits();
                    if (!parsed)
                        return std::unexpected(std::move(parsed.error()));
                    divisor = *parsed;
                }
                if (divisor == 0)
                    return std::unexpected(StarException("ABC duration has a zero divisor"));
                duration /= divisor;
            }
            return duration;
        };

        while (cursor != line.size()) {
            auto const head = line[cursor++];
            switch (head) {
                case '|':
                    now = lastBar + timing.barDuration;
                    if (!abc_time_in_range(now))
                        return std::unexpected(StarException("ABC bar time is out of range"));
                    lastBar = now;
                    // Repetition markers are consumed, not performed.
                    if (peek() == ':' || peek() == ']') {
                        ++cursor;
                    } else {
                        if (peek() == '[')
                            ++cursor;
                        while (String::is_ascii_number(peek()))
                            ++cursor;
                    }
                    accidentals = 0;
                    accidentalSpecified = false;
                    impliedAccidentals.clear();
                    continue;
                case ':':
                    if (cursor == line.size())
                        return std::unexpected(StarException("Truncated ABC repetition marker"));
                    cursor += abc_codepoint_width(line.substr(cursor));
                    continue;
                case '^':
                case '_':
                    if ((head == '^' && accidentals == std::numeric_limits<int>::max()) ||
                        (head == '_' && accidentals == std::numeric_limits<int>::min()))
                        return std::unexpected(StarException("ABC accidental is out of range"));
                    accidentals += head == '^' ? 1 : -1;
                    accidentalSpecified = true;
                    continue;
                case '=':
                    accidentals = 0;
                    accidentalSpecified = true;
                    continue;
                case '[':
                    grouped = true;
                    groupStart = result.size();
                    continue;
                case ']':
                    {
                        grouped = false;
                        if (tupleCount > 0)
                            --tupleCount;
                        auto factor = readDuration();
                        if (!factor)
                            return std::unexpected(std::move(factor.error()));
                        if (*factor != 1) {
                            for (auto i = groupStart; i < result.size(); ++i) {
                                result[i].duration *= *factor;
                                if (!abc_time_in_range(result[i].duration))
                                    return std::unexpected(
                                        StarException("ABC chord duration is out of range"));
                            }
                        }
                        now += groupDuration * *factor;
                        if (!abc_time_in_range(now))
                            return std::unexpected(StarException("ABC chord time is out of range"));
                        groupDuration = 0;
                        staccato = false;
                        continue;
                    }
                case '(':
                    {
                        if (!String::is_ascii_number(peek()))
                            continue;
                        int const p = line[cursor++] - '0';
                        int q = 0;
                        int r = 0;
                        if (peek() == ':') {
                            ++cursor;
                            if (String::is_ascii_number(peek()))
                                q = line[cursor++] - '0';
                            if (peek() == ':') {
                                ++cursor;
                                if (String::is_ascii_number(peek()))
                                    r = line[cursor++] - '0';
                            }
                        }
                        if (p == 0)
                            return std::unexpected(StarException("ABC tuplet has a zero count"));
                        if (q == 0) {
                            auto const compound = timing.compoundTupletDivisor;
                            q = std::array{0, 0, 3, 2, 3, compound, 2, compound, 3, compound}[p];
                        }
                        tupleCount = r == 0 ? p : r;
                        tupleFactor = static_cast<float>(q) / static_cast<float>(p);
                        continue;
                    }
                case '+':
                case '!':
                    {
                        auto const endDecoration = line.find(head, cursor);
                        cursor = endDecoration == line.npos ? line.size() : endDecoration + 1;
                        continue;
                    }
                case '.':
                    staccato = true;
                    continue;
                default:
                    break;
            }
            if (!String::is_ascii_letter(head))
                continue;

            auto const lower = String::to_lower(head);
            std::int64_t pitch = lower != static_cast<String::Char>(head) ? 60 : 72;
            while (peek() == ',') {
                ++cursor;
                pitch -= 12;
                if (pitch < std::numeric_limits<int>::min())
                    return std::unexpected(StarException("ABC octave is out of range"));
            }
            while (peek() == '\'') {
                ++cursor;
                pitch += 12;
                if (pitch > std::numeric_limits<int>::max())
                    return std::unexpected(StarException("ABC octave is out of range"));
            }
            if (lower == 'x' || lower == 'z') {
                pitch = 0;
            } else {
                if (lower < 'a' || lower > 'g')
                    return std::unexpected(
                        StarException(Star::format("Unrecognized note {}", head)));
                auto const degree =
                    static_cast<std::size_t>(lower < 'c' ? lower - 'a' + 5 : lower - 'c');
                pitch += std::array{0, 2, 4, 5, 7, 9, 11}[degree];
                if (!std::in_range<int>(pitch))
                    return std::unexpected(StarException("ABC pitch is out of range"));
                if (pitch != 0) {
                    auto const basePitch = static_cast<int>(pitch);
                    if (accidentalSpecified) {
                        impliedAccidentals[basePitch] = accidentals;
                        pitch += accidentals;
                    } else if (auto implied = impliedAccidentals.find_ref(basePitch)) {
                        pitch += implied->get();
                    } else {
                        pitch += keySignature[degree];
                    }
                }
            }
            accidentals = 0;
            accidentalSpecified = false;
            auto length = readDuration();
            if (!length)
                return std::unexpected(std::move(length.error()));
            double duration = *length * timing.noteDuration;
            if (tupleCount > 0)
                duration *= tupleFactor;
            if (!abc_time_in_range(duration))
                return std::unexpected(StarException("ABC note duration is out of range"));
            auto const audibleDuration = staccato ? duration * 0.5 : duration;

            if (pitch != 0) {
                if (!transpose) {
                    auto updated = abc_number<int>(transposeField);
                    if (!updated)
                        return std::unexpected(std::move(updated.error()));
                    transpose = *updated;
                }
                pitch += *transpose;
                if (!std::in_range<int>(pitch))
                    return std::unexpected(StarException("ABC transposition is out of range"));
                auto const note = static_cast<int>(pitch);
                auto const tied = peek() == '-';
                if (auto pending = pendingTies.find_ref(note)) {
                    auto& entry = result[pending->get()];
                    entry.duration += audibleDuration;
                    if (!abc_time_in_range(entry.duration))
                        return std::unexpected(
                            StarException("ABC tied note duration is out of range"));
                    if (!tied)
                        pendingTies.remove(note);
                } else {
                    auto mapping = note_mapping_(instrument_, species_, note);
                    if (!mapping)
                        return std::unexpected(std::move(mapping.error()));
                    auto const& sample = mapping->get();
                    auto file = random.sample_ref(sample.files());
                    if (!file)
                        return std::unexpected(std::move(file.error()));
                    strictlyOrdered = strictlyOrdered && lastEventTime < now;
                    lastEventTime = now;
                    result.push_back(
                        Note{file->get(), now, audibleDuration, sample.fadeout, sample.velocity});
                    if (tied)
                        pendingTies[note] = result.size() - 1;
                }
            }

            if (!grouped) {
                if (tupleCount > 0)
                    --tupleCount;
                now += duration;
                if (!abc_time_in_range(now))
                    return std::unexpected(StarException("ABC note time is out of range"));
                staccato = false;
            } else {
                groupDuration = groupDuration == 0 ? duration : std::min(groupDuration, duration);
            }
        }
    }

    // An overfull bar rewinds to its theoretical start. Keep the old sort,
    // including its order of equal timestamps, whenever comparison can matter.
    if (!strictlyOrdered)
        sort_by_key(result, [](Note const& note) { return note.timecode; });
    return result;
}

void Songbook::rewind_track_() {
    for (auto const& note : heldNotes_)
        note.audio->stop();
    pendingAudio_.clear();
    heldNotes_.clear();
    nextNote_ = 0;
}

void Songbook::clear_track_() {
    rewind_track_();
    track_.clear();
    noteMapping_.clear();
}

void Songbook::stop() {
    if (state_ == PlaybackState::Idle)
        return;
    clear_track_();
    state_ = PlaybackState::Idle;
    activeCooldown_ = 0;
    song_ = {};
    timeSourceInstance_.reset();
    pendingWireEpoch_.reset();
    scoreChanged_ = true;
}

void Songbook::play(Json const& song, String const& timeSource) {
    play_(song, timeSource, std::nullopt);
}

void Songbook::play_(Json const& song, String const& timeSource,
                     std::optional<std::int64_t> clockMs) {
    stop();
    song_ = song;
    timeSource_ = timeSource;
    auto const nowMs = clockMs ? *clockMs : time::milliseconds_since_epoch();
    if (timeSource_.empty()) {
        timeSource_ = Star::to_string(root_.random().next_u64());
        timeSourceInstance_ = synchronization_.acquire_anonymous(timeSource_, nowMs, nowMs);
    } else {
        timeSourceInstance_ = synchronization_.acquire(timeSource_, nowMs, nowMs);
    }
    state_ = PlaybackState::Pending;
    scoreChanged_ = true;
    activeCooldown_ = 3;
}

bool Songbook::active() const {
    return activeCooldown_ > 0;
}

bool Songbook::instrument_playing() const {
    if (!active() || heldNotes_.empty())
        return false;
    auto const now =
        seconds_since_epoch_(time::milliseconds_since_epoch(), timeSourceInstance_->epoch);
    return std::ranges::any_of(heldNotes_, [now](HeldNote const& note) {
        return note.start <= now && now <= note.end;
    });
}

std::optional<String> Songbook::time_source() const {
    return timeSource_;
}

std::optional<String> Songbook::instrument() const {
    return instrument_;
}

Json Songbook::song() const {
    return song_;
}

std::expected<void, StarException> Songbook::net_elements_need_load(bool full) {
    // Consume each bit independently, including on full reads.
    bool const score = songNetState_.pull_updated();
    bool const epoch = timeSourceEpochNetState_.pull_updated();
    bool const band = timeSourceNetState_.pull_updated();
    bool const activeChanged = activeNetState_.pull_updated();
    bool const instrument = instrumentNetState_.pull_updated();
    if (!full && !score && !epoch && !band && !activeChanged && !instrument)
        return {};
    if (band || full)
        timeSource_ = timeSourceNetState_.get();
    if (instrument || full)
        instrument_ = instrumentNetState_.get();
    if (!activeNetState_.get() || songNetState_.get().is_null()) {
        stop();
        scoreChanged_ = false;
        return {};
    }
    if (full || score || instrument || !active()) {
        clear_track_();
        song_ = songNetState_.get();
        state_ = PlaybackState::Pending;
    } else if (epoch || band) {
        // Re-time existing sample choices without recompiling or advancing the RNG.
        rewind_track_();
    }
    if (full || epoch || band || !timeSourceInstance_) {
        pendingWireEpoch_ = timeSourceEpochNetState_.get();
        timeSourceInstance_.reset();
    }
    scoreChanged_ = false;
    activeCooldown_ = 3;
    return {};
}

std::expected<void, StarException> Songbook::net_elements_need_store() {
    if (serverMode_)
        return {};
    if (scoreChanged_) {
        if (timeSourceInstance_) {
            auto const epoch = timeSourceInstance_->epoch;
            if ((clockOffset_ > 0 &&
                 epoch > std::numeric_limits<std::int64_t>::max() - clockOffset_) ||
                (clockOffset_ < 0 &&
                 epoch < std::numeric_limits<std::int64_t>::min() - clockOffset_))
                return std::unexpected(StarException("Songbook local epoch is out of range"));
            timeSourceEpochNetState_.set(timeSourceInstance_->wire_epoch_for(epoch + clockOffset_));
        }
        songNetState_.set(song_);
        scoreChanged_ = false;
    }
    activeNetState_.set(active());
    instrumentNetState_.set(instrument_);
    timeSourceNetState_.set(timeSource_);
    return {};
}

}  // namespace Star
