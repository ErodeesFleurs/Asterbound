module;

import std;
import star.format;
import star.mixer;

namespace Star {

class UniverseClient;
class WorldPainter;
class Root;
class Voice;

class MainMixer {
public:
    MainMixer(Root& root, unsigned sampleRate, unsigned channels);

    void set_universe_client(std::shared_ptr<UniverseClient> universeClient);
    // ClientApplication clears this borrow before releasing its painter.
    void set_world_painter(std::optional<std::reference_wrapper<WorldPainter>> worldPainter);
    // Borrows the client voice service; bind after construction and clear before it is destroyed.
    void set_voice(std::optional<std::reference_wrapper<Voice>> voice);

    [[nodiscard]] std::expected<void, StarException> update(float dt, bool muteSfx = false,
                                                            bool muteMusic = false);

    std::shared_ptr<Mixer> mixer() const;

    void set_speed(float speed);
    void set_volume(float volume, float rampTime = 0.0f);
    [[nodiscard]] std::expected<void, StarException>
    read(std::span<std::int16_t> sampleData, std::size_t frameCount, Mixer::ExtraMixFunction = {},
         bool muteOutput = false);
private:
    struct VolumeSetting {
        std::optional<float> raw;
        float amplitude = 0.0f;
    };

    std::reference_wrapper<Root> root_;
    std::optional<std::reference_wrapper<Voice>> voice_;
    std::shared_ptr<UniverseClient> universeClient_;
    std::optional<std::reference_wrapper<WorldPainter>> worldPainter_;
    std::shared_ptr<Mixer> mixer_;
    std::array<bool, 4> mutedGroups_{};
    std::array<std::optional<float>, 4> groupVolumes_{};
    std::array<VolumeSetting, 3> volumeSettings_{};
    // Audio thread only. Gain in sample-rate units, so ramps span callbacks exactly.
    std::optional<unsigned> outputGain_;
};

}  // namespace Star

export module star.main_mixer;

export namespace Star {
using ::Star::UniverseClient;
using ::Star::WorldPainter;
using ::Star::MainMixer;
}  // namespace Star
