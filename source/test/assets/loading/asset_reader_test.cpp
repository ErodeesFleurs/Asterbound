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

const GameTestRegistration SLICE_READER_CONTRACTS(
    "AssetsTest", "AssetSliceReadersKeepPositionAndBackendSpecificCloneMode",
    [](GameTest& fixture) {
        TestDirectory directory(fixture.root().random());
        ASSERT_TRUE(directory);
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
