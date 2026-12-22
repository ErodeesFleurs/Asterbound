import std;
import star.asset_source;
import star.byte_array;
import star.format;
import star.image;
import star.io_device;
import star.memory_asset_source;
import star.string;
import star.vector;

#include "gtest/gtest.h"

using namespace Star;

TEST(AssetsTest, MemoryReadersPinBytesAndPixelsAcrossReplacementAndDestruction) {
    auto const original = ByteArray::from_string(std::string_view("A\0\x80\xff"
                                                                  "xy",
                                                                  6));
    for (bool useImage : {false, true}) {
        SCOPED_TRACE(useImage ? "image" : "bytes");
        std::unique_ptr<IODevice> reader;
        std::unique_ptr<IODevice> clone;
        std::unique_ptr<IODevice> latest;
        auto const replacement = useImage ? ByteArray::from_string("new") : ByteArray(3, 0);
        {
            MemoryAssetSource source("pinned");
            if (useImage) {
                Image pixels(2, 1, PixelFormat::RGB24);
                std::ranges::copy(std::as_bytes(original.span()),
                                  std::as_writable_bytes(pixels.span()).begin());
                source.set("/entry", pixels);
                std::ranges::fill(pixels.span(), 0);
            } else {
                source.set("/entry", original);
            }
            auto bytes = source.read("/entry");
            ASSERT_TRUE(bytes);
            EXPECT_EQ(*bytes, original);
            auto opened = source.open("/entry");
            ASSERT_TRUE(opened);
            reader = std::move(*opened);
            ASSERT_TRUE(reader->seek(2));
            auto copied = reader->clone();
            ASSERT_TRUE(copied);
            clone = std::move(*copied);

            for (unsigned i = 0; i != 64; ++i)
                source.set(Star::format("/other-{}", i), ByteArray{});
            if (useImage)
                source.set("/entry", replacement);
            else
                source.set("/entry", Image(1, 1, PixelFormat::RGB24));
            auto reopened = source.open("/entry");
            ASSERT_TRUE(reopened);
            latest = std::move(*reopened);
            // Leave the new image in its source until destruction; explicitly erase the new bytes.
            if (useImage) {
                ASSERT_TRUE(source.erase("/entry"));
                EXPECT_FALSE(source.open("/entry"));
            }
        }
        auto newBytes = latest->read_bytes(replacement.size());
        ASSERT_TRUE(newBytes);
        EXPECT_EQ(*newBytes, replacement);
        auto tail = reader->read_bytes(4);
        ASSERT_TRUE(tail);
        EXPECT_EQ(*tail, original.substr(2, 4));
        reader.reset();
        auto clonedTail = clone->read_bytes(4);
        ASSERT_TRUE(clonedTail);
        EXPECT_EQ(*clonedTail, original.substr(2, 4));
        ASSERT_TRUE(clone->seek(0));
        auto all = clone->read_bytes(6);
        ASSERT_TRUE(all);
        EXPECT_EQ(*all, original);
    }
}

TEST(AssetsTest, MemoryReaderSeeksClampFromCorrectOriginAndLeaveFailedAbsoluteUnchanged) {
    MemoryAssetSource source("seek");
    source.set("/entry", ByteArray::from_string("012345"));
    auto stream = source.open("/entry");
    ASSERT_TRUE(stream);
    auto& reader = **stream;
    ASSERT_TRUE(reader.seek(2));
    ASSERT_TRUE(reader.seek(1, IOSeek::End));
    EXPECT_EQ(reader.pos(), 5);
    EXPECT_FALSE(reader.seek(-1));
    EXPECT_FALSE(reader.seek(7));
    EXPECT_EQ(reader.pos(), 5);
    std::array<char, 3> buffer{'!', '!', '!'};
    EXPECT_EQ(reader.read(buffer), 1u);
    EXPECT_EQ((std::array<char, 3>{'5', '!', '!'}), buffer);
    EXPECT_EQ(reader.at_end(), true);
    EXPECT_EQ(reader.read(buffer), 0u);

    constexpr auto LOW = std::numeric_limits<StreamOffset>::min();
    constexpr auto HIGH = std::numeric_limits<StreamOffset>::max();
    ASSERT_TRUE(reader.seek(LOW, IOSeek::Relative));
    EXPECT_EQ(reader.pos(), 0);
    EXPECT_EQ(reader.read({}), 0u);
    EXPECT_EQ(reader.pos(), 0);
    ASSERT_TRUE(reader.seek(HIGH, IOSeek::Relative));
    EXPECT_EQ(reader.pos(), 6);
    ASSERT_TRUE(reader.seek(HIGH, IOSeek::End));
    EXPECT_EQ(reader.pos(), 0);
    ASSERT_TRUE(reader.seek(LOW, IOSeek::End));
    EXPECT_EQ(reader.pos(), 6);

    source.set("/empty", ByteArray{});
    auto empty = source.open("/empty");
    ASSERT_TRUE(empty);
    ASSERT_TRUE((*empty)->seek(0, IOSeek::End));
    EXPECT_EQ((*empty)->at_end(), true);
    EXPECT_EQ((*empty)->read(buffer), 0u);
    EXPECT_FALSE((*empty)->seek(1));
}

TEST(AssetsTest, MemoryReaderPositionalReadSharesCopyAndPreservesPosition) {
    ByteArray const original = ByteArray::from_string("0123456789ab");
    for (bool useImage : {false, true}) {
        SCOPED_TRACE(useImage ? "image" : "bytes");
        std::unique_ptr<IODevice> reader;
        std::unique_ptr<IODevice> clone;
        {
            MemoryAssetSource source("positional");
            if (useImage) {
                Image pixels(4, 1, PixelFormat::RGB24);
                std::ranges::copy(std::as_bytes(original.span()),
                                  std::as_writable_bytes(pixels.span()).begin());
                source.set("/data", pixels);
            } else {
                source.set("/data", original);
            }
            auto stream = source.open("/data");
            ASSERT_TRUE(stream);
            reader = std::move(*stream);

            // Negative offset rejected
            std::array<char, 3> buffer{'!', '!', '!'};
            auto negative = reader->read_absolute(-1, buffer);
            ASSERT_FALSE(negative);
            EXPECT_TRUE(negative.error().is<IOException>());
            EXPECT_NE(negative.error().what().find("Asset seek position is out of range"),
                      std::string::npos);
            EXPECT_EQ(reader->pos(), 0);

            // Past end rejected
            auto pastEnd = reader->read_absolute(13, buffer);
            ASSERT_FALSE(pastEnd);
            EXPECT_TRUE(pastEnd.error().is<IOException>());
            EXPECT_NE(pastEnd.error().what().find("Asset seek position is out of range"),
                      std::string::npos);
            EXPECT_EQ(reader->pos(), 0);

            // At end returns 0
            EXPECT_EQ(reader->read_absolute(12, buffer), 0u);
            EXPECT_EQ((std::array<char, 3>{'!', '!', '!'}), buffer);
            EXPECT_EQ(reader->pos(), 0);

            // Short read near end
            EXPECT_EQ(reader->read_absolute(10, buffer), 2u);
            EXPECT_EQ((std::array<char, 3>{'a', 'b', '!'}), buffer);
            EXPECT_EQ(reader->pos(), 0);

            // Position-preserving read
            ASSERT_TRUE(reader->seek(5));
            std::fill(buffer.begin(), buffer.end(), '!');
            EXPECT_EQ(reader->read_absolute(2, buffer), 3u);
            EXPECT_EQ((std::array<char, 3>{'2', '3', '4'}), buffer);
            EXPECT_EQ(reader->pos(), 5);

            // Clone inherits position but reads independently
            auto cloned = reader->clone();
            ASSERT_TRUE(cloned);
            clone = std::move(*cloned);
            EXPECT_EQ(clone->pos(), 5);
            std::fill(buffer.begin(), buffer.end(), '!');
            EXPECT_EQ(clone->read_absolute(7, buffer), 3u);
            EXPECT_EQ((std::array<char, 3>{'7', '8', '9'}), buffer);
            EXPECT_EQ(clone->pos(), 5);
            EXPECT_EQ(reader->pos(), 5);

            // Sequential read after positional
            EXPECT_EQ(reader->read(buffer), 3u);
            EXPECT_EQ((std::array<char, 3>{'5', '6', '7'}), buffer);
            EXPECT_EQ(reader->pos(), 8);

            // Replace entry; old reader still valid
            source.set("/data", ByteArray::from_string("new"));
            std::fill(buffer.begin(), buffer.end(), '!');
            EXPECT_EQ(reader->read_absolute(0, buffer), 3u);
            EXPECT_EQ((std::array<char, 3>{'0', '1', '2'}), buffer);
            EXPECT_EQ(clone->read_absolute(11, buffer), 1u);
            EXPECT_EQ((std::array<char, 3>{'b', '1', '2'}), buffer);
        }

        // Readers survive source destruction
        std::array<char, 2> tail{'!', '!'};
        EXPECT_EQ(reader->read_absolute(8, tail), 2u);
        EXPECT_EQ((std::array<char, 2>{'8', '9'}), tail);
        EXPECT_EQ(reader->pos(), 8);
        EXPECT_EQ(clone->read(tail), 2u);
        EXPECT_EQ((std::array<char, 2>{'5', '6'}), tail);
        EXPECT_EQ(clone->pos(), 7);
    }
}
