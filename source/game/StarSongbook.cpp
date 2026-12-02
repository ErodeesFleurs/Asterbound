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
                                                std::optional<std::int64_t> wire_epoch)
    : epoch(epoch),
      m_keepalive(now),
      m_wire_epoch(wire_epoch) {}

void SongbookSynchronization::TimeSource::heartbeat(std::int64_t now) noexcept {
    m_keepalive.store(now, std::memory_order_relaxed);
}

std::int64_t SongbookSynchronization::TimeSource::wire_epoch_for(std::int64_t proposed) {
    std::lock_guard lock(m_wire_mutex);
    if (!m_wire_epoch)
        m_wire_epoch = proposed;
    return *m_wire_epoch;
}

bool SongbookSynchronization::TimeSource::expired(std::int64_t now) const noexcept {
    auto keepalive = m_keepalive.load(std::memory_order_relaxed);
    return now > keepalive && elapsed_milliseconds(now, keepalive) > 5000;
}

bool SongbookSynchronization::TimeSource::match_wire_epoch(std::int64_t wire_epoch,
                                                           std::int64_t translated_epoch) {
    std::lock_guard lock(m_wire_mutex);
    if (m_wire_epoch)
        return *m_wire_epoch == wire_epoch;

    // Converting a remote world timestamp back to wall milliseconds can round by one.
    if (elapsed_milliseconds(std::max(epoch, translated_epoch), std::min(epoch, translated_epoch)) >
        1)
        return false;
    m_wire_epoch = wire_epoch;
    return true;
}

std::shared_ptr<SongbookSynchronization::TimeSource>
SongbookSynchronization::acquire(String const& band, std::int64_t epoch, std::int64_t now) {
    std::lock_guard lock(m_mutex);
    prune(now);
    auto& clocks = m_bands.try_emplace(band).first->second;
    if (clocks.named_local && !clocks.named_local->expired(now))
        return clocks.named_local;
    if (auto anonymous = clocks.anonymous_local.lock(); anonymous && !anonymous->expired(now))
        return anonymous;
    if (clocks.preferred_remote && !(*clocks.preferred_remote)->second->expired(now))
        return (*clocks.preferred_remote)->second;

    clocks.named_local = std::make_shared<TimeSource>(epoch, now, std::nullopt);
    clocks.anonymous_local.reset();
    return clocks.named_local;
}

std::shared_ptr<SongbookSynchronization::TimeSource>
SongbookSynchronization::acquire_anonymous(String const& label, std::int64_t epoch,
                                           std::int64_t now) {
    std::lock_guard lock(m_mutex);
    prune(now);
    auto source = std::make_shared<TimeSource>(epoch, now, std::nullopt);
    auto& clocks = m_bands.try_emplace(label).first->second;
    clocks.named_local.reset();
    clocks.anonymous_local = source;
    return source;
}

std::shared_ptr<SongbookSynchronization::TimeSource>
SongbookSynchronization::acquire_remote(String const& band, std::int64_t wire_epoch,
                                        std::int64_t epoch, std::int64_t now) {
    std::lock_guard lock(m_mutex);
    prune(now);
    auto& clocks = m_bands.try_emplace(band).first->second;
    auto found = clocks.remote.lower_bound(wire_epoch);
    if (found != clocks.remote.end() && found->first == wire_epoch &&
        !found->second->expired(now)) {
        if (!clocks.preferred_remote || (*clocks.preferred_remote)->second->expired(now))
            clocks.preferred_remote = found;
        return found->second;
    }
    if (clocks.named_local && !clocks.named_local->expired(now) &&
        clocks.named_local->match_wire_epoch(wire_epoch, epoch))
        return clocks.named_local;
    if (auto anonymous = clocks.anonymous_local.lock();
        anonymous && !anonymous->expired(now) && anonymous->match_wire_epoch(wire_epoch, epoch))
        return anonymous;

    // A new published epoch gets its own timeline. Peers still using an older
    // epoch can rejoin it by wire identity without changing the named default.
    auto source = std::make_shared<TimeSource>(epoch, now, wire_epoch);
    if (found != clocks.remote.end() && found->first == wire_epoch)
        found->second = source;
    else
        found = clocks.remote.emplace_hint(found, wire_epoch, source);
    clocks.preferred_remote = found;
    return source;
}

void SongbookSynchronization::prune(std::int64_t now) {
    if (m_sweep_band == m_bands.end())
        m_sweep_band = m_bands.begin();

    // Sweep incrementally on acquisition, never in the playback heartbeat.
    for (int remaining = 8; remaining != 0 && m_sweep_band != m_bands.end(); --remaining) {
        auto& clocks = m_sweep_band->second;
        if (!m_sweep_remote) {
            if (clocks.named_local && clocks.named_local->expired(now))
                clocks.named_local.reset();
            if (auto anonymous = clocks.anonymous_local.lock();
                !anonymous || anonymous->expired(now))
                clocks.anonymous_local.reset();
            m_sweep_remote = clocks.remote.begin();
        } else if (*m_sweep_remote != clocks.remote.end()) {
            auto clock = (*m_sweep_remote)++;
            if (clock->second->expired(now)) {
                if (clocks.preferred_remote && *clocks.preferred_remote == clock)
                    clocks.preferred_remote.reset();
                clocks.remote.erase(clock);
            }
        }

        if (*m_sweep_remote == clocks.remote.end()) {
            m_sweep_remote.reset();
            if (!clocks.named_local && clocks.anonymous_local.expired() && clocks.remote.empty())
                m_sweep_band = m_bands.erase(m_sweep_band);
            else
                ++m_sweep_band;
        }
    }
}

Songbook::Songbook(ConstructionKey, Root& root, String const& species)
    : m_root(root),
      m_synchronization(root.songbook_synchronization()),
      m_species(species) {}

std::expected<std::shared_ptr<Songbook>, StarException> Songbook::create(Root& root,
                                                                         String const& species) {
    auto songbook = std::make_shared<Songbook>(ConstructionKey{}, root, species);
    // Legacy wire order; NPCs additionally gate the group at version 6.
    for (auto element : std::initializer_list<
             std::reference_wrapper<NetElement>>{songbook->m_song_net_state,
                                                 songbook->m_time_source_epoch_net_state,
                                                 songbook->m_time_source_net_state,
                                                 songbook->m_active_net_state,
                                                 songbook->m_instrument_net_state}) {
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
Songbook::note_mapping(String const& instrument, String const& species, int note) {
    if (m_note_mapping.empty()) {
        auto assets = m_root.assets();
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
        auto fallback_fadeout = tuning->get_double("fadeout");
        if (!fallback_fadeout)
            return std::unexpected(std::move(fallback_fadeout.error()));

        auto valid_fadeout = [](double fadeout) {
            return is_finite(fadeout) && fadeout >= 0 && fadeout * 1000.0 < 0x1p63;
        };
        if (!valid_fadeout(*fallback_fadeout))
            return std::unexpected(
                StarException::format("Invalid fallback fadeout for instrument '{}'", instrument));

        Map<int, NoteMapping> note_map;
        for (auto const& [key, entry] : **mapping) {
            auto pitch = lexical_cast<int>(key);
            if (!pitch)
                return std::unexpected(std::move(pitch.error()));
            auto frequency = entry.get_double("f");
            if (!frequency)
                return std::unexpected(std::move(frequency.error()));
            if (!is_finite(*frequency) || *frequency <= 0)
                return std::unexpected(
                    StarException::format("Invalid frequency for instrument '{}' note {}",
                                          instrument, *pitch));
            auto fadeout = entry.get_double("fadeOut", *fallback_fadeout);
            if (!fadeout)
                return std::unexpected(std::move(fadeout.error()));
            if (!valid_fadeout(*fadeout))
                return std::unexpected(
                    StarException::format("Invalid fadeout for instrument '{}' note {}", instrument,
                                          *pitch));

            List<String> files;
            auto add_file = [&](String file) -> std::expected<void, StarException> {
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
            auto has_file = entry.contains("file");
            if (!has_file)
                return std::unexpected(std::move(has_file.error()));
            if (*has_file) {
                auto file = entry.get_string("file", "");
                if (!file)
                    return std::unexpected(std::move(file.error()));
                if (auto added = add_file(std::move(*file)); !added)
                    return std::unexpected(std::move(added.error()));
            } else {
                auto has_files = entry.contains("files");
                if (!has_files)
                    return std::unexpected(std::move(has_files.error()));
                if (*has_files) {
                    auto entries = entry.get("files").and_then(
                        [](Json const& value) { return value.array_ptr(); });
                    if (!entries)
                        return std::unexpected(std::move(entries.error()));
                    files.reserve((*entries)->size());
                    for (auto const& file_entry : **entries) {
                        auto file = file_entry.to_string();
                        if (!file)
                            return std::unexpected(std::move(file.error()));
                        if (auto added = add_file(std::move(*file)); !added)
                            return std::unexpected(std::move(added.error()));
                    }
                }
            }
            auto bank =
                files.empty() ? nullptr : std::make_shared<List<String> const>(std::move(files));
            note_map.insert_or_assign(*pitch, NoteMapping{.sample_bank = std::move(bank),
                                                          .frequency = *frequency,
                                                          .fadeout = *fadeout});
        }

        // Only explicitly mapped pitches are playable. An entry without its own
        // samples inherits from the nearest lower entry that names a sample bank.
        std::optional<std::reference_wrapper<NoteMapping const>> base;
        for (auto& [key, entry] : note_map) {
            if (entry.sample_bank) {
                base = std::cref(entry);
            } else if (base) {
                auto ratio = entry.frequency / base->get().frequency;
                if (!is_finite(ratio) || ratio < std::numeric_limits<float>::denorm_min() ||
                    ratio > std::numeric_limits<float>::max())
                    return std::unexpected(
                        StarException::format("Invalid pitch ratio for instrument '{}' note {}",
                                              instrument, key));
                entry.sample_bank = base->get().sample_bank;
                entry.velocity = ratio;
            }
        }
        m_note_mapping = std::move(note_map);
    }

    auto mapping = m_note_mapping.find(note);
    if (mapping == m_note_mapping.end() || !mapping->second.sample_bank)
        return std::unexpected(
            StarException::format("No sample mapping for instrument '{}' note {}", instrument,
                                  note));
    return std::cref(mapping->second);
}

std::expected<void, StarException> Songbook::update(EntityMode mode, World& world) {
    m_server_mode = world.isServer();
    if (m_server_mode || (m_state == PlaybackState::Idle && mode != EntityMode::Master))
        return {};

    auto now_ms = Time::milliseconds_since_epoch();
    // A master can publish play() between ticks. Replicas need the world clock
    // only when translating a new epoch.
    if (mode == EntityMode::Master || m_pending_wire_epoch) {
        double const offset = world.epochTime() * 1000.0 - static_cast<double>(now_ms);
        if (!is_finite(offset) || offset < -0x1p63 || offset >= 0x1p63)
            return std::unexpected(StarException("Songbook world clock is out of range"));
        m_clock_offset = static_cast<std::int64_t>(offset);
    }
    if (m_state == PlaybackState::Idle)
        return {};
    if (m_pending_wire_epoch) {
        auto const epoch = *m_pending_wire_epoch;
        if ((m_clock_offset > 0 &&
             epoch < std::numeric_limits<std::int64_t>::min() + m_clock_offset) ||
            (m_clock_offset < 0 &&
             epoch > std::numeric_limits<std::int64_t>::max() + m_clock_offset)) {
            stop();
            return std::unexpected(StarException("Songbook network epoch is out of range"));
        }
        m_time_source_instance =
            m_synchronization.acquire_remote(m_time_source, epoch, epoch - m_clock_offset, now_ms);
        m_pending_wire_epoch.reset();
    }
    if (m_state == PlaybackState::Pending) {
        auto parsed = m_song.get("abc")
                          .and_then([](Json const& field) { return field.string_ptr(); })
                          .and_then([&](std::shared_ptr<String const> const& abc) {
                              return parse_abc(*abc);
                          });
        if (!parsed) {
            stop();
            return m_root.logger().error_exception("Failed to handle abc",
                                                   ExceptionDiagnostic(parsed.error()));
        }
        m_track = std::move(*parsed);
        m_state = PlaybackState::Playing;
        // Compiling a cold or long score can span the scheduling window.
        now_ms = Time::milliseconds_since_epoch();
    }
    if (mode == EntityMode::Master && --m_active_cooldown <= 0) {
        stop();
        return {};
    }
    return playback(now_ms);
}

std::expected<std::shared_ptr<AudioInstance>, StarException>
Songbook::create_note_audio(Assets const& assets, String const& file) {
    constexpr std::size_t clip_limit = 32;
    constexpr std::size_t byte_limit = 16 * 1024 * 1024;
    auto cached = m_sample_cache.find(file);
    if (cached != m_sample_cache.end()) {
        m_sample_cache.move_to_back(cached);
        return AudioInstance::create(*cached->second.audio);
    }

    auto sample = assets.audio(file);
    if (!sample)
        return std::unexpected(std::move(sample.error()));
    std::optional<Audio> decoded;
    if ((*sample)->compressed()) {
        auto copy = (*sample)->clone();
        if (!copy)
            return std::unexpected(std::move(copy.error()));
        if (auto result = copy->uncompress(); !result)
            return std::unexpected(std::move(result.error()));
        decoded.emplace(std::move(*copy));
    }

    auto const& pcm = decoded ? *decoded : **sample;
    auto bytes = pcm.pcm_storage_bytes();
    if (!bytes || *bytes > byte_limit)
        return AudioInstance::create(pcm);

    while (m_sample_cache.size() == clip_limit || m_sample_bytes > byte_limit - *bytes) {
        auto oldest = m_sample_cache.begin();
        m_sample_bytes -= oldest->second.bytes;
        m_sample_cache.erase(oldest);
    }
    std::shared_ptr<Audio const> audio =
        decoded ? std::make_shared<Audio>(std::move(*decoded)) : std::move(*sample);
    auto inserted = m_sample_cache.try_emplace(file, CachedSample{std::move(audio), *bytes}).first;
    m_sample_bytes += *bytes;
    return AudioInstance::create(*inserted->second.audio);
}

double Songbook::seconds_since_epoch(std::int64_t now_ms, std::int64_t epoch) noexcept {
    if (now_ms >= epoch)
        return static_cast<double>(elapsed_milliseconds(now_ms, epoch)) / 1000.0;
    return -static_cast<double>(elapsed_milliseconds(epoch, now_ms)) / 1000.0;
}

std::expected<void, StarException> Songbook::playback(std::int64_t now_ms) {
    if (m_next_note == m_track.size() && m_held_notes.empty() && m_pending_audio.empty()) {
        stop();
        return {};
    }
    auto const epoch = m_time_source_instance->epoch;
    m_time_source_instance->heartbeat(now_ms);
    auto const now = seconds_since_epoch(now_ms, epoch);
    m_held_notes.filter([this](HeldNote const& note) {
        if (note.audio->finished())
            return false;
        note.audio->set_position(m_position);
        return true;
    });

    std::shared_ptr<Assets const> assets;
    while (m_next_note < m_track.size()) {
        auto const& note = m_track[m_next_note];
        if (note.timecode > now + 0.5)
            break;
        if (now - note.timecode > 1.0) {
            ++m_next_note;
            continue;
        }

        auto offset = note.timecode * 1000.0;
        auto duration = note.duration * 1000.0;
        auto fadeout = note.fadeout * 1000.0;
        auto finite = classify_finite(offset, duration, fadeout);
        if (!finite[0] || offset < -0x1p63 || offset >= 0x1p63 || !finite[1] || duration < 0 ||
            duration >= 0x1p63 || !finite[2] || fadeout < 0 || fadeout >= 0x1p63) {
            ++m_next_note;
            return std::unexpected(StarException("Songbook note is outside the mixer clock range"));
        }
        auto offset_ms = static_cast<std::int64_t>(offset);
        auto duration_ms = static_cast<std::int64_t>(duration);
        constexpr auto min_clock = std::numeric_limits<std::int64_t>::min();
        constexpr auto max_clock = std::numeric_limits<std::int64_t>::max();
        if ((offset_ms >= 0 && epoch > max_clock - offset_ms) ||
            (offset_ms < 0 && epoch < min_clock - offset_ms)) {
            ++m_next_note;
            return std::unexpected(StarException("Songbook note start overflows the mixer clock"));
        }
        auto start = epoch + offset_ms;
        if (start > max_clock - duration_ms) {
            ++m_next_note;
            return std::unexpected(StarException("Songbook note stop overflows the mixer clock"));
        }

        if (!assets) {
            auto loaded = m_root.assets();
            if (!loaded)
                return std::unexpected(std::move(loaded.error()));
            assets = std::move(*loaded);
            auto asset_epoch = assets->reload_epoch();
            if (m_sample_epoch != asset_epoch || m_sample_assets.owner_before(assets) ||
                assets.owner_before(m_sample_assets)) {
                m_sample_cache.clear();
                m_sample_bytes = 0;
                m_sample_assets = assets;
                m_sample_epoch = asset_epoch;
            }
        }
        auto audio = create_note_audio(*assets, note.file);
        if (!audio)
            return std::unexpected(std::move(audio.error()));
        (*audio)->set_mixer_group(MixerGroup::Instruments);
        (*audio)->set_pitch_multiplier(static_cast<float>(note.velocity));
        (*audio)->set_clock_start(start);
        (*audio)->set_clock_stop(start + duration_ms, static_cast<std::int64_t>(fadeout));
        (*audio)->set_position(m_position);

        m_held_notes.push_back(HeldNote{*audio, note.timecode, note.timecode + note.duration});
        m_pending_audio.push_back(std::move(*audio));
        ++m_next_note;
    }
    return {};
}

std::expected<void, StarException>
Songbook::collect_render_events(RenderCallback& render_callback) {
    if (m_delivering_audio || m_pending_audio.empty())
        return {};

    m_delivering_audio = true;
    auto reset = make_scope_exit([this] { m_delivering_audio = false; });
    for (auto remaining = m_pending_audio.size(); remaining != 0; --remaining) {
        // Hold only the current instance across the callback. stop/play/update can
        // replace the queue, but cannot recreate this instance's identity.
        auto audio = m_pending_audio.front();
        auto added = render_callback.add_audio(audio);
        if (!added)
            return std::unexpected(std::move(added.error()));
        if (m_pending_audio.empty() || m_pending_audio.front() != audio)
            break;
        m_pending_audio.pop_front();
    }
    return {};
}

void Songbook::keep_alive(String const& instrument, Vec2F const& position) {
    if (instrument != m_instrument) {
        m_instrument = instrument;
        if (m_state == PlaybackState::Playing) {
            clear_track();
            m_state = PlaybackState::Pending;
        }
    }
    m_position = position;
    if (active())
        m_active_cooldown = 3;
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
    constexpr std::string_view bom = "\xef\xbb\xbf";
    while (!text.empty()) {
        if (text.starts_with(bom))
            text.remove_prefix(bom.size());
        else if (String::is_space(static_cast<unsigned char>(text.front())))
            text.remove_prefix(1);
        else
            break;
    }
    while (!text.empty()) {
        if (text.ends_with(bom))
            text.remove_suffix(bom.size());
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

String canonical_abc_key(std::string_view text, bool normalize_tabs) {
    std::string key;
    key.reserve(text.size());
    for (auto c : text) {
        if (c == ' ' || (normalize_tabs && c == '\t'))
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
    double note_duration;
    double bar_duration;
    int compound_tuplet_divisor;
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
    auto const full_note_duration = (*pulse)[1] * seconds / (*pulse)[0];
    AbcTiming timing{(*note)[0] * full_note_duration / (*note)[1],
                     (*beats)[0] * full_note_duration / (*beats)[1],
                     (*beats)[1] == 8 && ((*beats)[0] == 6 || (*beats)[0] == 9 || (*beats)[0] == 12)
                         ? 3
                         : 2};
    auto const finite =
        classify_finite(full_note_duration, timing.note_duration, timing.bar_duration);
    if (!finite[0] || !finite[1] || !finite[2] || !abc_time_in_range(timing.note_duration) ||
        !abc_time_in_range(timing.bar_duration))
        return std::unexpected(StarException("ABC timing is out of range"));
    return timing;
}

}  // namespace

std::expected<List<Songbook::Note>, StarException> Songbook::parse_abc(String const& abc) {
    std::string_view remaining = abc.utf8();
    // Do not advance RNG for a song whose UTF-8 is invalid, even in a comment.
    auto valid_utf8 = utf8_length(remaining);
    if (!valid_utf8)
        return std::unexpected(std::move(valid_utf8.error()));
    List<Note> result;

    std::string_view key_field = "c";
    std::string_view meter_field = "C";
    std::string_view length_field = "C";
    std::string_view tempo_field = "120";
    std::string_view transpose_field = "0";
    bool key_dirty = true;
    bool timing_dirty = true;
    std::optional<int> transpose;

    auto set_field = [&](std::string_view text) {
        auto const split = text.find(':');
        if (split == text.npos)
            return;
        auto const name = trim_abc_field(text.substr(0, split));
        auto const value = trim_abc_field(text.substr(split + 1));
        if (name == "K" && key_field != value) {
            key_field = value;
            key_dirty = true;
        } else if (name == "M" && meter_field != value) {
            meter_field = value;
            timing_dirty = true;
        } else if (name == "L" && length_field != value) {
            length_field = value;
            timing_dirty = true;
        } else if (name == "Q" && tempo_field != value) {
            tempo_field = value;
            timing_dirty = true;
        } else if (name == "Transpose" && transpose_field != value) {
            transpose_field = value;
            transpose.reset();
        }
    };

    std::shared_ptr<JsonObject const> key_config;
    auto read_key_signature = [&]() -> std::expected<std::array<int, 7>, StarException> {
        if (!key_config) {
            // Borrow one current asset generation for this parse only.
            auto assets = m_root.assets();
            if (!assets)
                return std::unexpected(std::move(assets.error()));
            auto keys = (*assets)->json("/songbook.config:keys");
            if (!keys)
                return std::unexpected(std::move(keys.error()));
            auto object = keys->object_ptr();
            if (!object)
                return std::unexpected(std::move(object.error()));
            key_config = std::move(*object);
        }

        auto key = canonical_abc_key(key_field, true);
        StringSet aliases;
        for (;;) {
            auto signature = key_config->find(key);
            if (signature == key_config->end()) {
                auto logged = m_root.logger().info("Failed to find key {}, falling back to C", key);
                if (!logged)
                    return std::unexpected(std::move(logged.error()));
                key = "c";
                signature = key_config->find(key);
                if (signature == key_config->end())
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
                auto value = entry.to_int();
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

    auto& random = m_root.random();
    std::array<int, 7> key_signature{};
    AbcTiming timing{};
    double now = 0;
    double last_bar = 0;
    bool strictly_ordered = true;
    double last_event_time = -0x1p63;
    int accidentals = 0;
    bool accidental_specified = false;
    Map<int, int> implied_accidentals;
    Map<int, std::size_t> pending_ties;
    bool grouped = false;
    std::size_t group_start = 0;
    double group_duration = 0;
    int tuple_count = 0;
    double tuple_factor = 0;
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
            auto field_space = [](char c) { return c == ' ' || c == '\t'; };
            if (line.size() >= 3 && field_space(line[1]) && field_space(line[2]))
                set_field(line.substr(3));
            continue;
        }
        line = line.substr(0, line.find('%'));
        auto const field_width = abc_codepoint_width(line);
        if (field_width < line.size() && line[field_width] == ':' && line.front() != '|') {
            set_field(line);
            continue;
        }

        if (key_dirty) {
            auto mapping = read_key_signature();
            if (!mapping)
                return std::unexpected(std::move(mapping.error()));
            key_signature = *mapping;
            key_dirty = false;
        }
        if (timing_dirty) {
            auto updated = abc_timing(meter_field, length_field, tempo_field);
            if (!updated)
                return std::unexpected(std::move(updated.error()));
            timing = *updated;
            timing_dirty = false;
        }

        std::size_t cursor = 0;
        auto peek = [&] { return cursor == line.size() ? '\0' : line[cursor]; };
        auto read_digits = [&] {
            auto const start = cursor;
            while (String::is_ascii_number(peek()))
                ++cursor;
            return abc_number<int>(line.substr(start, cursor - start));
        };
        auto read_duration = [&]() -> std::expected<double, StarException> {
            double duration = 1;
            if (String::is_ascii_number(peek())) {
                auto multiplier = read_digits();
                if (!multiplier)
                    return std::unexpected(std::move(multiplier.error()));
                duration = *multiplier;
            }
            if (peek() == '/') {
                ++cursor;
                int divisor = 2;
                if (String::is_ascii_number(peek())) {
                    auto parsed = read_digits();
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
                    now = last_bar + timing.bar_duration;
                    if (!abc_time_in_range(now))
                        return std::unexpected(StarException("ABC bar time is out of range"));
                    last_bar = now;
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
                    accidental_specified = false;
                    implied_accidentals.clear();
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
                    accidental_specified = true;
                    continue;
                case '=':
                    accidentals = 0;
                    accidental_specified = true;
                    continue;
                case '[':
                    grouped = true;
                    group_start = result.size();
                    continue;
                case ']':
                    {
                        grouped = false;
                        if (tuple_count > 0)
                            --tuple_count;
                        auto factor = read_duration();
                        if (!factor)
                            return std::unexpected(std::move(factor.error()));
                        if (*factor != 1) {
                            for (auto i = group_start; i < result.size(); ++i) {
                                result[i].duration *= *factor;
                                if (!abc_time_in_range(result[i].duration))
                                    return std::unexpected(
                                        StarException("ABC chord duration is out of range"));
                            }
                        }
                        now += group_duration * *factor;
                        if (!abc_time_in_range(now))
                            return std::unexpected(StarException("ABC chord time is out of range"));
                        group_duration = 0;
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
                            auto const compound = timing.compound_tuplet_divisor;
                            q = std::array{0, 0, 3, 2, 3, compound, 2, compound, 3, compound}[p];
                        }
                        tuple_count = r == 0 ? p : r;
                        tuple_factor = static_cast<float>(q) / static_cast<float>(p);
                        continue;
                    }
                case '+':
                case '!':
                    {
                        auto const end_decoration = line.find(head, cursor);
                        cursor = end_decoration == line.npos ? line.size() : end_decoration + 1;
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
                    auto const base_pitch = static_cast<int>(pitch);
                    if (accidental_specified) {
                        implied_accidentals[base_pitch] = accidentals;
                        pitch += accidentals;
                    } else if (auto implied = implied_accidentals.find_ref(base_pitch)) {
                        pitch += implied->get();
                    } else {
                        pitch += key_signature[degree];
                    }
                }
            }
            accidentals = 0;
            accidental_specified = false;
            auto length = read_duration();
            if (!length)
                return std::unexpected(std::move(length.error()));
            double duration = *length * timing.note_duration;
            if (tuple_count > 0)
                duration *= tuple_factor;
            if (!abc_time_in_range(duration))
                return std::unexpected(StarException("ABC note duration is out of range"));
            auto const audible_duration = staccato ? duration * 0.5 : duration;

            if (pitch != 0) {
                if (!transpose) {
                    auto updated = abc_number<int>(transpose_field);
                    if (!updated)
                        return std::unexpected(std::move(updated.error()));
                    transpose = *updated;
                }
                pitch += *transpose;
                if (!std::in_range<int>(pitch))
                    return std::unexpected(StarException("ABC transposition is out of range"));
                auto const note = static_cast<int>(pitch);
                auto const tied = peek() == '-';
                if (auto pending = pending_ties.find_ref(note)) {
                    auto& entry = result[pending->get()];
                    entry.duration += audible_duration;
                    if (!abc_time_in_range(entry.duration))
                        return std::unexpected(
                            StarException("ABC tied note duration is out of range"));
                    if (!tied)
                        pending_ties.remove(note);
                } else {
                    auto mapping = note_mapping(m_instrument, m_species, note);
                    if (!mapping)
                        return std::unexpected(std::move(mapping.error()));
                    auto const& sample = mapping->get();
                    auto file = random.sample_ref(sample.files());
                    if (!file)
                        return std::unexpected(std::move(file.error()));
                    strictly_ordered = strictly_ordered && last_event_time < now;
                    last_event_time = now;
                    result.push_back(
                        Note{file->get(), now, audible_duration, sample.fadeout, sample.velocity});
                    if (tied)
                        pending_ties[note] = result.size() - 1;
                }
            }

            if (!grouped) {
                if (tuple_count > 0)
                    --tuple_count;
                now += duration;
                if (!abc_time_in_range(now))
                    return std::unexpected(StarException("ABC note time is out of range"));
                staccato = false;
            } else {
                group_duration =
                    group_duration == 0 ? duration : std::min(group_duration, duration);
            }
        }
    }

    // An overfull bar rewinds to its theoretical start. Keep the old sort,
    // including its order of equal timestamps, whenever comparison can matter.
    if (!strictly_ordered)
        sort_by_key(result, [](Note const& note) { return note.timecode; });
    return result;
}

void Songbook::rewind_track() {
    for (auto const& note : m_held_notes)
        note.audio->stop();
    m_pending_audio.clear();
    m_held_notes.clear();
    m_next_note = 0;
}

void Songbook::clear_track() {
    rewind_track();
    m_track.clear();
    m_note_mapping.clear();
}

void Songbook::stop() {
    if (m_state == PlaybackState::Idle)
        return;
    clear_track();
    m_state = PlaybackState::Idle;
    m_active_cooldown = 0;
    m_song = {};
    m_time_source_instance.reset();
    m_pending_wire_epoch.reset();
    m_score_changed = true;
}

void Songbook::play(Json const& song, String const& time_source) {
    stop();
    m_song = song;
    m_time_source = time_source;
    auto const now_ms = Time::milliseconds_since_epoch();
    if (m_time_source.empty()) {
        m_time_source = Star::to_string(m_root.random().next_u64());
        m_time_source_instance = m_synchronization.acquire_anonymous(m_time_source, now_ms, now_ms);
    } else {
        m_time_source_instance = m_synchronization.acquire(m_time_source, now_ms, now_ms);
    }
    m_state = PlaybackState::Pending;
    m_score_changed = true;
    m_active_cooldown = 3;
}

bool Songbook::active() const {
    return m_active_cooldown > 0;
}

bool Songbook::instrument_playing() const {
    if (!active() || m_held_notes.empty())
        return false;
    auto const now =
        seconds_since_epoch(Time::milliseconds_since_epoch(), m_time_source_instance->epoch);
    return std::ranges::any_of(m_held_notes, [now](HeldNote const& note) {
        return note.start <= now && now <= note.end;
    });
}

std::optional<String> Songbook::time_source() const {
    return m_time_source;
}

std::optional<String> Songbook::instrument() const {
    return m_instrument;
}

Json Songbook::song() const {
    return m_song;
}

std::expected<void, StarException> Songbook::net_elements_need_load(bool full) {
    // Consume each bit independently, including on full reads.
    bool const score = m_song_net_state.pull_updated();
    bool const epoch = m_time_source_epoch_net_state.pull_updated();
    bool const band = m_time_source_net_state.pull_updated();
    bool const active_changed = m_active_net_state.pull_updated();
    bool const instrument = m_instrument_net_state.pull_updated();
    if (!full && !score && !epoch && !band && !active_changed && !instrument)
        return {};
    if (band || full)
        m_time_source = m_time_source_net_state.get();
    if (instrument || full)
        m_instrument = m_instrument_net_state.get();
    if (!m_active_net_state.get() || m_song_net_state.get().is_null()) {
        stop();
        m_score_changed = false;
        return {};
    }
    if (full || score || instrument || !active()) {
        clear_track();
        m_song = m_song_net_state.get();
        m_state = PlaybackState::Pending;
    } else if (epoch || band) {
        // Re-time existing sample choices without recompiling or advancing the RNG.
        rewind_track();
    }
    if (full || epoch || band || !m_time_source_instance) {
        m_pending_wire_epoch = m_time_source_epoch_net_state.get();
        m_time_source_instance.reset();
    }
    m_score_changed = false;
    m_active_cooldown = 3;
    return {};
}

std::expected<void, StarException> Songbook::net_elements_need_store() {
    if (m_server_mode)
        return {};
    if (m_score_changed) {
        if (m_time_source_instance) {
            auto const epoch = m_time_source_instance->epoch;
            if ((m_clock_offset > 0 &&
                 epoch > std::numeric_limits<std::int64_t>::max() - m_clock_offset) ||
                (m_clock_offset < 0 &&
                 epoch < std::numeric_limits<std::int64_t>::min() - m_clock_offset))
                return std::unexpected(StarException("Songbook local epoch is out of range"));
            m_time_source_epoch_net_state.set(
                m_time_source_instance->wire_epoch_for(epoch + m_clock_offset));
        }
        m_song_net_state.set(m_song);
        m_score_changed = false;
    }
    m_active_net_state.set(active());
    m_instrument_net_state.set(m_instrument);
    m_time_source_net_state.set(m_time_source);
    return {};
}

}  // namespace Star
