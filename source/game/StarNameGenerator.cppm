module;
import std;
import star.string;
import star.format;
import star.json;
import star.random;

namespace Star {
class Assets;
class ContentRuntime;

struct NameGeneratorExceptionTag {
    static constexpr std::string_view name() {
        return "NameGeneratorException";
    }
};
using NameGeneratorException = StarError<NameGeneratorExceptionTag, StarException>;

class PatternedNameGenerator {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };
public:
    PatternedNameGenerator(ConstructionKey, ContentRuntime& content, RandomService& random)
        : content_(content),
          random_(random) {}
    [[nodiscard]] static std::expected<std::shared_ptr<PatternedNameGenerator>, StarException>
    create(Assets const& assets, ContentRuntime& content, RandomService& random);

    [[nodiscard]] std::expected<String, StarException>
    generate_name(String const& rulesAsset) const;
    [[nodiscard]] std::expected<String, StarException> generate_name(String const& rulesAsset,
                                                                     std::uint64_t seed) const;
    [[nodiscard]] std::expected<String, StarException> generate_name(String const& rulesAsset,
                                                                     RandomSource& random) const;
private:
    struct MarkovSource {
        std::size_t prefixSize;
        std::size_t endSize;
        StringList starts;
        StringMap<StringList> chains;
        StringSet ends;
    };

    [[nodiscard]] std::expected<String, StarException> process_rule_(JsonArray const& rule,
                                                                     RandomSource& random) const;

    [[nodiscard]] std::expected<bool, StarException> is_profane_(String const& name) const;

    [[nodiscard]] static std::expected<MarkovSource, StarException>
    make_markov_source_(std::size_t prefixSize, std::size_t endSize, StringList sourceNames);

    ContentRuntime& content_;
    RandomService& random_;
    StringMap<MarkovSource> markovSources_;
    std::vector<std::string> profanityFilter_;
};

}  // namespace Star

export module star.name_generator;

export namespace Star {
using ::Star::NameGeneratorExceptionTag;
using ::Star::NameGeneratorException;
using ::Star::PatternedNameGenerator;
}  // namespace Star
