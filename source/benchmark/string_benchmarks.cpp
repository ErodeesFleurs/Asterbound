#include <cstdio>
#include <benchmark/benchmark.h>

import std;
import star.format;
import star.benchmark_runner;
import star.string;
import star.string_view;
import star.shell_parser;

namespace {
using Star::String;
using Star::StringList;
enum class operation {
    replace_dense,
    replace_missing,
    replace_sparse,
    rsplit,
    rsplit_any,
    split_any,
    join,
    join_with,
    lower,
    upper,
    rot13,
    at,
    substr,
    slice,
    erase,
    trim,
    replace_folded,
    extract,
    rextract,
    pad_left,
    pad_right
};

struct fixture {
    String source;
    String token;
    StringList parts;
    std::string replaced;
    std::string joined;
    std::size_t codepoints;
};

fixture make_fixture(std::string_view kind, std::size_t count) {
    std::string token = kind == "ASCII" ? "aZ" : kind == "UTF8" ? "é水aZ" : std::string("a\0Z", 3);
    std::string source, replaced, joined;
    StringList parts;
    parts.reserve(count);
    for (std::size_t i = 0; i != count; ++i) {
        source += token;
        source += ',';
        replaced += "Q,";
        if (i)
            joined += '|';
        joined += token;
        parts.push_back(String(std::string_view(token)));
    }
    return {String(std::move(source)), String(std::move(token)),
            std::move(parts),          std::move(replaced),
            std::move(joined),         count * (kind == "ASCII" ? 3 : kind == "UTF8" ? 5 : 4)};
}

template <operation Op>
auto evaluate(fixture const& f) {
    if constexpr (Op == operation::replace_dense)
        return f.source.replace(f.token, "Q");
    else if constexpr (Op == operation::replace_missing)
        return f.source.replace("not-present", "Q");
    else if constexpr (Op == operation::replace_sparse)
        return f.source.replace("Za", "Q", String::CaseInsensitive);
    else if constexpr (Op == operation::replace_folded)
        return f.source.replace("z,", "Q", String::CaseInsensitive);
    else if constexpr (Op == operation::pad_left)
        return f.source.pad_left(f.codepoints + 129, "水.");
    else if constexpr (Op == operation::pad_right)
        return f.source.pad_right(f.codepoints + 129, "水.");
    else if constexpr (Op == operation::extract || Op == operation::rextract) {
        String remainder = f.source;
        auto token = Op == operation::extract ? remainder.extract(",") : remainder.rextract(",");
        using Result = std::expected<std::pair<String, String>, Star::StarException>;
        if (!token)
            return Result(std::unexpected(std::move(token.error())));
        return Result(std::in_place, std::move(*token), std::move(remainder));
    } else if constexpr (Op == operation::rsplit)
        return f.source.rsplit(String(","), 4);
    else if constexpr (Op == operation::rsplit_any)
        return f.source.rsplit_any(",", 4);
    else if constexpr (Op == operation::split_any)
        return f.source.split_any(",");
    else if constexpr (Op == operation::join)
        return f.parts.join("|");
    else if constexpr (Op == operation::join_with)
        return String::join_with("|", f.source, f.source, f.source, f.source, f.source, f.source,
                                 f.source, f.source);
    else if constexpr (Op == operation::lower)
        return f.source.to_lower();
    else if constexpr (Op == operation::upper)
        return f.source.to_upper();
    else if constexpr (Op == operation::rot13)
        return f.source.rot13();
    else if constexpr (Op == operation::at)
        return f.source.at(f.codepoints / 2);
    else if constexpr (Op == operation::substr)
        return f.source.substr(f.codepoints / 2, 5);
    else if constexpr (Op == operation::slice) {
        auto start = static_cast<int>(f.codepoints / 2);
        return f.source.slice(start, start + 5);
    } else if constexpr (Op == operation::erase) {
        String copy(f.source);
        auto result = copy.erase(f.codepoints / 2, 5);
        if (!result)
            return std::expected<String, Star::StarException>(
                std::unexpected(std::move(result.error())));
        return std::expected<String, Star::StarException>(std::move(copy));
    } else
        return f.source.trim(",");
}

void escape(String const& text) {
    benchmark::DoNotOptimize(text.utf8().data());
    benchmark::DoNotOptimize(text.utf8().size());
}
void escape(std::pair<String, String> const& output) {
    escape(output.first);
    escape(output.second);
}
void escape(StringList const& parts) {
    for (auto const& part : parts)
        escape(part);
}
void escape(char32_t point) {
    benchmark::DoNotOptimize(point);
}

template <operation Op>
bool validate(fixture const& f) {
    auto output = evaluate<Op>(f);
    if constexpr (Op == operation::join)
        return output.utf8() == f.joined;
    else {
        if (!output)
            return false;
        if constexpr (Op == operation::replace_dense)
            return output->utf8() == f.replaced;
        else if constexpr (Op == operation::replace_folded) {
            std::string expected;
            for (auto const& token : f.parts) {
                expected.append(token.utf8(), 0, token.utf8().size() - 1);
                expected += 'Q';
            }
            return output->utf8() == expected;
        } else if constexpr (Op == operation::pad_left || Op == operation::pad_right) {
            std::string padding;
            for (int i = 0; i < 65; ++i)
                padding += "水.";
            if constexpr (Op == operation::pad_left)
                return output->utf8() == padding + f.source.utf8();
            else
                return output->utf8() == f.source.utf8() + padding;
        } else if constexpr (Op == operation::extract || Op == operation::rextract) {
            auto source = std::string_view(f.source.utf8());
            auto bytes = f.token.utf8().size();
            auto remainder = Op == operation::extract ? source.substr(bytes + 1)
                                                      : source.substr(0, source.size() - bytes - 2);
            return output->first == f.token && output->second.utf8() == remainder;
        } else if constexpr (Op == operation::replace_missing || Op == operation::replace_sparse)
            return *output == f.source;
        else if constexpr (Op == operation::rsplit || Op == operation::rsplit_any) {
            if (output->size() != 5)
                return false;
            std::string prefix;
            auto retained = f.parts.size() - (Op == operation::rsplit ? 3 : 4);
            for (std::size_t i = 0; i != retained; ++i) {
                if (i)
                    prefix += ',';
                prefix += f.token.utf8();
            }
            if ((*output)[0].utf8() != prefix)
                return false;
            for (std::size_t i = 1; i < output->size(); ++i)
                if ((*output)[i] != ((Op == operation::rsplit && i == 4) ? String() : f.token))
                    return false;
            return true;
        } else if constexpr (Op == operation::split_any)
            return *output == f.parts;
        else if constexpr (Op == operation::join_with) {
            std::string expected;
            for (int i = 0; i != 8; ++i) {
                if (i)
                    expected += '|';
                expected += f.source.utf8();
            }
            return output->utf8() == expected;
        } else if constexpr (Op == operation::lower || Op == operation::upper ||
                             Op == operation::rot13) {
            auto expected = f.source.utf8();
            for (auto& c : expected) {
                if constexpr (Op == operation::lower) {
                    if (c >= 'A' && c <= 'Z')
                        c += 'a' - 'A';
                } else if constexpr (Op == operation::upper) {
                    if (c >= 'a' && c <= 'z')
                        c -= 'a' - 'A';
                } else if ((c >= 'a' && c <= 'm') || (c >= 'A' && c <= 'M'))
                    c += 13;
                else if ((c >= 'n' && c <= 'z') || (c >= 'N' && c <= 'Z'))
                    c -= 13;
            }
            return output->utf8() == expected;
        } else if constexpr (Op == operation::trim) {
            auto expected = f.source.utf8();
            expected.pop_back();
            return output->utf8() == expected;
        } else {
            auto wide = f.source.wide_string();
            if (!wide)
                return false;
            if constexpr (Op == operation::at)
                return *output == (*wide)[f.codepoints / 2];
            else if constexpr (Op == operation::substr || Op == operation::slice) {
                auto expected =
                    String::create(std::u32string_view(*wide).substr(f.codepoints / 2, 5));
                return expected && *output == *expected;
            } else {
                wide->erase(f.codepoints / 2, 5);
                auto expected = String::create(std::u32string_view(*wide));
                return expected && *output == *expected;
            }
        }
    }
}

template <operation Op>
void measure(benchmark::State& state, std::string_view kind) {
    auto f = make_fixture(kind, static_cast<std::size_t>(state.range(0)));
    if (!validate<Op>(f)) {
        state.SkipWithError("String output differs from independent expected bytes/codepoints");
        return;
    }
    state.SetLabel("complete owning output/destruction timed; fixture and full validation untimed");
    for (auto _ : state) {
        (void)_;
        benchmark::ClobberMemory();
        auto output = evaluate<Op>(f);
        if constexpr (Op == operation::join)
            escape(output);
        else {
            if (!output) {
                state.SkipWithError("String operation failed");
                return;
            }
            escape(*output);
        }
    }
    state.SetBytesProcessed(state.iterations() * static_cast<std::int64_t>(f.source.utf8().size()));
}

template <operation Op>
void register_operation(char const* name) {
    for (auto kind : {"ASCII", "UTF8", "EmbeddedNUL"}) {
        auto label = std::format("String/{}/{}/Fragments", name, kind);
        benchmark::RegisterBenchmark(label.c_str(),
                                     [kind](benchmark::State& state) { measure<Op>(state, kind); })
            ->Arg(8)
            ->Arg(256);
    }
}

void measure_shell_words(benchmark::State& state, std::string_view kind) {
    std::string input;
    StringList expected;
    if (kind == "Short") {
        input = "warp home";
        expected = {"warp", "home"};
    } else if (kind == "ManyArgs") {
        for (int index = 0; index < 96; ++index) {
            input += " arg";
            expected.emplace_back("arg");
        }
    } else if (kind == "LongPath") {
        for (int index = 0; index < 128; ++index)
            input += "/assets";
        expected.emplace_back(input);
    } else {
        std::string decoded;
        for (int index = 0; index < 64; ++index) {
            input += R"(a\n\t\\)";
            decoded += "a\n\t\\";
        }
        expected.emplace_back(decoded);
    }
    String command(input);
    auto parse = [&] { return Star::split_shell_words(command); };
    auto check = parse();
    if (!check || *check != expected) {
        state.SkipWithError("shell words differ from expected");
        return;
    }
    for (auto _ : state) {
        auto words = parse();
        benchmark::DoNotOptimize(words);
    }
    state.SetBytesProcessed(state.iterations() * static_cast<std::int64_t>(input.size()));
}

template <typename Search>
requires requires(Search const& search, Star::StringView const& text,
                  Star::StringView const& needle) {
    { search(text, needle) } -> std::same_as<std::expected<std::size_t, Star::StarException>>;
}
void register_view_search(std::string_view name, std::string text, std::string needle,
                          std::size_t expected, Search search) {
    benchmark::RegisterBenchmark(std::format("StringView/{}", name).c_str(), [text =
                                                                                  std::move(text),
                                                                              needle =
                                                                                  std::move(needle),
                                                                              expected, search](
                                                                                 benchmark::State&
                                                                                     state) {
        Star::StringView source(text), pattern(needle);
        auto check = search(source, pattern);
        if (!check || *check != expected) {
            state.SkipWithError("StringView search returned the wrong codepoint position");
            return;
        }
        for (auto _ : state) {
            benchmark::ClobberMemory();
            auto result = search(source, pattern);
            benchmark::DoNotOptimize(result);
        }
    });
}

void register_view_searches() {
    using Star::StringView;
    auto find = [](StringView const& text, StringView const& needle) { return text.find(needle); };
    auto member = [](StringView const& text, StringView const& needle) {
        return text.find_first_of(needle);
    };
    auto last = [](StringView const& text, StringView const& needle) { return text.rfind(needle); };
    register_view_search("ShortAsciiEarlyHit", "open tab", "pen", 1, find);
    register_view_search("LongAsciiMiss", std::string(4096, 'a'), "xy", std::string::npos, find);
    register_view_search("CommonPrefix", std::string(1024, 'a') + 'b', "aaaaaaaaaaaaaaab", 1009,
                         find);
    std::string mixed;
    for (int i = 0; i < 128; ++i)
        mixed += "ab水";
    register_view_search("MixedCaseFold", mixed + "πXYZ", "πxyz", 384,
                         [](StringView const& text, StringView const& needle) {
                             return text.find(needle, 0, String::CaseInsensitive);
                         });
    register_view_search("SingletonMembership", std::string(1024, 'a') + '.', ".", 1024, member);
    register_view_search("WhitespaceMembership", mixed + " ", "", 384, member);
    register_view_search("LastSubstring", std::string(1024, 'a') + "aba", "aa", 1023, last);
    register_view_search("LastCharacter", mixed + 'a', "", 384,
                         [](StringView const& text, StringView const&) {
                             return text.rfind(U'a');
                         });
}

}  // namespace

int main(int argc, char** argv) {
    return Star::run_benchmarks(argc, argv, [](int) {
        register_view_searches();
        for (auto kind : {"Short", "ManyArgs", "LongPath", "DenseEscapes"})
            benchmark::RegisterBenchmark(std::format("ShellWords/{}", kind).c_str(),
                                         [kind](benchmark::State& state) {
                                             measure_shell_words(state, kind);
                                         });
        register_operation<operation::replace_dense>("ReplaceDense");
        register_operation<operation::replace_missing>("ReplaceMissing");
        register_operation<operation::replace_sparse>("ReplaceInsensitiveMiss");
        register_operation<operation::replace_folded>("ReplaceInsensitiveHit");
        register_operation<operation::extract>("Extract");
        register_operation<operation::rextract>("ReverseExtract");
        register_operation<operation::pad_left>("PadLeft");
        register_operation<operation::pad_right>("PadRight");
        register_operation<operation::rsplit>("ReverseSplit");
        register_operation<operation::rsplit_any>("ReverseSplitAny");
        register_operation<operation::split_any>("SplitAny");
        register_operation<operation::join>("Join");
        register_operation<operation::join_with>("JoinWith");
        register_operation<operation::lower>("Lower");
        register_operation<operation::upper>("Upper");
        register_operation<operation::rot13>("Rot13");
        register_operation<operation::at>("AtMiddle");
        register_operation<operation::substr>("SubstringMiddle");
        register_operation<operation::slice>("SliceMiddle");
        register_operation<operation::erase>("EraseMiddle");
        register_operation<operation::trim>("Trim");
        return 0;
    });
}
