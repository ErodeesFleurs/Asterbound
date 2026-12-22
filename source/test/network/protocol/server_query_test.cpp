import std;
import star.server_query;
import star.data_stream_devices;
import star.string;
import star.format;

#include "gtest/gtest.h"

using namespace Star;

TEST(ServerQuery, PlayerCountMatchesCompleteRecords) {
    using namespace std::chrono_literals;
    server_query::Timestamp now{300s};
    std::vector<server_query::Player> players;
    for (unsigned i = 0; i < 256; ++i)
        players.emplace_back(String(std::to_string(i)), now - 1500ms);

    DataStreamBuffer response;
    for (unsigned size : {1u, 255u, 256u, 0u}) {
        SCOPED_TRACE(size);
        ASSERT_TRUE(server_query::write_players(response, std::span(players).first(size), now));
        auto bytes = response.span();
        ASSERT_GE(bytes.size(), 6u);
        EXPECT_EQ(std::string_view(bytes.data(), 5), "\xff\xff\xff\xff\x44");
        auto count = static_cast<unsigned char>(bytes[5]);
        EXPECT_EQ(count, std::min(size, 255u));
        bytes = bytes.subspan(6);
        for (unsigned i = 0; i < count; ++i) {
            auto name = std::to_string(i);
            ASSERT_GE(bytes.size(), name.size() + 10);
            EXPECT_EQ(static_cast<unsigned char>(bytes.front()), i);
            EXPECT_EQ(std::string_view(bytes.data() + 1, name.size()), name);
            bytes = bytes.subspan(name.size() + 1);
            // NUL and zero score are exact; converting milliseconds may round by one ULP.
            EXPECT_EQ(std::string_view(bytes.data(), 5), std::string_view("\0\0\0\0\0", 5));
            std::uint32_t bits;
            std::memcpy(&bits, bytes.data() + 5, sizeof(bits));
            if constexpr (std::endian::native == std::endian::big)
                bits = std::byteswap(bits);
            EXPECT_FLOAT_EQ(std::bit_cast<float>(bits), 1.5f);
            bytes = bytes.subspan(9);
        }
        EXPECT_TRUE(bytes.empty());
    }
}
