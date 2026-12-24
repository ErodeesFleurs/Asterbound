module;

import std;
import star.text_formatter;

namespace Star {

// Addresses and module identities belong to the capture site. Only symbol
// resolution is deferred; this value has no diagnostic or rendering cache.
class NativeStack {
public:
    static NativeStack capture();
    void append_to(TextBuffer& output) const;
private:
    static constexpr std::size_t STACK_LIMIT = 256;
    struct Module {
        std::uintptr_t base;
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
        std::uint32_t imageSize;
        std::uint32_t timestamp;
        std::wstring path;

        bool operator==(Module const&) const = default;
#else
        std::string path;
#endif
    };
#ifdef STAR_SYSTEM_FAMILY_WINDOWS
    static Module describe_module_(std::uintptr_t base);
#endif
    struct Frame {
        std::uintptr_t address;
        std::size_t module = std::numeric_limits<std::size_t>::max();
    };
    std::vector<Module> modules_;
    std::vector<Frame> frames_;
};

}  // namespace Star

export module star.native_stack;

export namespace Star {
using ::Star::NativeStack;
}
