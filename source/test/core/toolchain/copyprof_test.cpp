import std;
import star.byte_array;

namespace {

// Keep reads and writes observable even with optimized libc++ inline methods.
template <class Buffer>
[[clang::noinline]] void check_copy(Buffer const& source, bool modify) {
    auto copy = source;
    volatile char& byte = copy[1024];
    if (modify)
        byte = 'b';
    if (byte != (modify ? 'b' : 'a') || source[1024] != 'a')
        std::abort();
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 3)
        return 1;
    std::string_view buffer = argv[1];
    std::string_view mode = argv[2];
    if (mode != "readonly" && mode != "modified")
        return 1;
    if (buffer == "vector")
        check_copy(std::vector<char>(4096, 'a'), mode == "modified");
    else if (buffer == "bytes")
        check_copy(Star::ByteArray(4096, 'a'), mode == "modified");
    else
        return 1;
}
