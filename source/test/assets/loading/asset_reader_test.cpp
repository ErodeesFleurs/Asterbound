import star.json;
import star.json_extra;
import star.ordered_map;
import star.list;
import star.hash;
import star.data_stream;
import star.string_view;
import star.asset_path;
import star.ref_ptr;
import star.io_device;
import star.string;
import star.file;
import star.format;
import std;
import star.assets;
import star.asset_source;
import star.directory_asset_source;
import star.memory_asset_source;
import star.packed_asset_source;
import star.data_stream_devices;
import star.data_stream_extra;
import star.buffer;
import star.image;
import star.byte_array;
import star.vector;
import star.game_test;
import star.root;
import star.logging;
import star.algorithm;

#include "gtest/gtest.h"

using namespace Star;

const GameTestRegistration MEMORY_READER_LIFETIME(
    "AssetsTest", "MemoryReadersPinBytesAndPixelsAcrossReplacementAndDestruction", [](GameTest&) {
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
    });

const GameTestRegistration
    MEMORY_READER_SEEKS("AssetsTest",
                        "MemoryReaderSeeksClampFromCorrectOriginAndLeaveFailedAbsoluteUnchanged",
                        [](GameTest&) {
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
                        });

const GameTestRegistration SLICE_READER_CONTRACTS(
    "AssetsTest", "AssetSliceReadersKeepPositionAndBackendSpecificCloneMode",
    [](GameTest& fixture) {
        auto directory = File::temporary_directory(fixture.root().random());
        ASSERT_TRUE(directory);
        auto cleanup = make_scope_exit([&] { EXPECT_TRUE(File::remove_all(*directory)); });
        String entry("/slice");
        ASSERT_TRUE(File::write_file(String("abcdef"), File::relative_to(*directory, "slice")));
        auto loose = DirectoryAssetSource::create(fixture.root().logger(), *directory);
        ASSERT_TRUE(loose);
        auto packedPath = File::relative_to(*directory, "assets.pak");
        ASSERT_TRUE(PackedAssetSource::build(**loose, packedPath));
        auto packed = PackedAssetSource::create(packedPath);
        ASSERT_TRUE(packed);
        MemoryAssetSource memory("slice test");
        memory.set(entry, ByteArray::from_string("abcdef"));

        for (auto* source : std::array<AssetSource*, 2>{&memory, packed->get()}) {
            bool isPacked = source != &memory;
            SCOPED_TRACE(isPacked ? "packed" : "memory");
            auto stream = source->open(entry);
            ASSERT_TRUE(stream);
            auto& reader = **stream;
            EXPECT_EQ(reader.device_name(),
                      isPacked ? Star::format("{}:{}", packedPath, entry) : entry);
            EXPECT_EQ(reader.size(), 6);
            ASSERT_TRUE(reader.seek(4, IOSeek::End));
            EXPECT_EQ(reader.pos(), 2);
            EXPECT_EQ(reader.at_end(), false);

            std::array<char, 3> output{'!', '!', '!'};
            EXPECT_EQ(reader.read_absolute(5, output), 1u);
            EXPECT_EQ((std::array<char, 3>{'f', '!', '!'}), output);
            EXPECT_EQ(reader.pos(), 2);
            auto outside = reader.read_absolute(7, output);
            ASSERT_FALSE(outside);
            EXPECT_TRUE(outside.error().is<IOException>());
            EXPECT_NE(outside.error().what().find("Asset seek position is out of range"),
                      std::string::npos);
            EXPECT_EQ(reader.pos(), 2);

            auto write = reader.write_absolute(0, std::span<char const>("x", 1));
            ASSERT_FALSE(write);
            EXPECT_TRUE(write.error().is<IOException>());
            EXPECT_NE(write.error().what().find("Assets IODevices are read-only"),
                      std::string::npos);
            EXPECT_EQ(reader.pos(), 2);

            ASSERT_TRUE(reader.close());
            auto clone = reader.clone();
            ASSERT_TRUE(clone);
            EXPECT_EQ(reader.mode(), IOMode::Closed);
            EXPECT_EQ((*clone)->mode(), isPacked ? IOMode::Read : IOMode::Closed);
            EXPECT_EQ(reader.read_bytes(1), ByteArray::from_string("c"));
            EXPECT_EQ((*clone)->pos(), 2);
            EXPECT_EQ((*clone)->read_bytes(2), ByteArray::from_string("cd"));

            if (isPacked) {
                ASSERT_TRUE(reader.seek(1));
                auto writable = File::open(packedPath, IOMode::ReadWrite);
                ASSERT_TRUE(writable);
                ASSERT_TRUE(
                    (*writable)->resize(18));  // Keep two bytes of the payload at offset 16.
                EXPECT_EQ(reader.read({}), 0u);
                auto partial = reader.read(output);
                ASSERT_FALSE(partial);
                EXPECT_TRUE(partial.error().is<IOException>());
                EXPECT_NE(partial.error().what().find(
                              "Failed to read full buffer in read_full_absolute"),
                          std::string::npos);
                EXPECT_EQ(reader.pos(), 1);
                EXPECT_EQ(reader.read_bytes(1), ByteArray::from_string("b"));
            }
        }
    });

const GameTestRegistration MEMORY_READER_POSITIONAL(
    "AssetsTest", "MemoryReaderPositionalReadSharesCopyAndPreservesPosition", [](GameTest&) {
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
    });
