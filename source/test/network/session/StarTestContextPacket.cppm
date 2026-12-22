export module star.test_context_packet;
import std;
import star.byte_array;
import star.data_stream;
import star.data_stream_devices;
import star.data_stream_extra;
import star.format;
import star.net_compatibility;
import star.string;

export namespace Star {

std::expected<ByteArray, StarException> update_packet(NetCompatibilityRules rules,
                                                      ByteArray const& rpc, ByteArray const& ship,
                                                      StringMap<ByteArray> const& custom,
                                                      ByteArray const& net) {
    DataStreamBuffer out;
    out.set_stream_compatibility_version(rules);
    if (auto fields = out << rpc << ship; !fields)
        return std::unexpected(std::move(fields.error()));
    if (rules.version() >= 15) {
        if (auto field = out.write(custom); !field)
            return std::unexpected(std::move(field.error()));
    }
    if (auto field = out.write(net); !field)
        return std::unexpected(std::move(field.error()));
    return out.take_data();
}

}  // namespace Star
