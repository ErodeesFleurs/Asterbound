#include <cxxabi.h>
#include <dlfcn.h>
#include <unwind.h>
#ifdef STAR_SYSTEM_LINUX
#include <errno.h>
#include <link.h>
#endif

import std;
import star.native_stack;
import star.text_formatter;

namespace Star {

[[gnu::noinline]] NativeStack NativeStack::capture() {
    // Use the compiler runtime already linked into the executable. In particular,
    // glibc's backtrace() may try to load a separate libgcc_s at first use.
    std::array<std::uintptr_t, STACK_LIMIT + 1> addresses;
    auto remaining = std::span(addresses).subspan(0);
    _Unwind_Backtrace(
        [](_Unwind_Context* context, void* data) {
            auto& slots = *static_cast<std::span<std::uintptr_t>*>(data);
            auto ip = _Unwind_GetIP(context);
            if (!ip)
                return _URC_END_OF_STACK;
            // A return PC can point into the next function. Use the call site for
            // both the loader lookup and offline symbolization.
            slots.front() = ip - 1;
            slots = slots.subspan(1);
            return slots.empty() ? _URC_END_OF_STACK : _URC_NO_REASON;
        },
        &remaining);

    NativeStack stack;
    auto count = addresses.size() - remaining.size();
    if (count <= 1)
        return stack;
    stack.frames_.reserve(count - 1);
    for (auto address : std::span(addresses).subspan(1, count - 1))
        stack.frames_.push_back({address});

#ifdef STAR_SYSTEM_LINUX
    // dladdr scans the dynamic symbols of the executable. A short diagnostic
    // needs none of them: identify all images in one pass over the load map.
    dl_iterate_phdr(
        [](dl_phdr_info* image, std::size_t, void* data) {
            auto& trace = *static_cast<NativeStack*>(data);
            auto index = trace.modules_.size();
            std::optional<std::uintptr_t> base;
            for (auto const& segment : std::span(image->dlpi_phdr, image->dlpi_phnum)) {
                if (segment.p_type != PT_LOAD)
                    continue;
                auto start = image->dlpi_addr + segment.p_vaddr;
                // PT_LOAD headers are ordered by virtual address. The first
                // mapping, not the relocation bias, is dladdr's base for ET_EXEC.
                if (!base)
                    base = start;
                if (!(segment.p_flags & PF_X))
                    continue;
                for (auto& frame : trace.frames_) {
                    if (frame.address - start >= segment.p_memsz)
                        continue;
                    if (index == trace.modules_.size()) {
                        auto path = *image->dlpi_name ? image->dlpi_name : program_invocation_name;
                        trace.modules_.push_back({*base, path});
                    }
                    frame.module = index;
                }
            }
            return 0;
        },
        &stack);
#else
    for (auto& frame : stack.frames_) {
        Dl_info info{};
        if (!dladdr(reinterpret_cast<void const*>(frame.address), &info) || !info.dli_fname)
            continue;
        auto base = reinterpret_cast<std::uintptr_t>(info.dli_fbase);
        auto found = std::ranges::find(stack.modules_, base, &Module::base);
        frame.module = static_cast<std::size_t>(found - stack.modules_.begin());
        if (found == stack.modules_.end())
            stack.modules_.push_back({base, info.dli_fname});
    }
#endif
    return stack;
}

void NativeStack::append_to(TextBuffer& output) const {
    output.append("Stack trace (most recent call first):");
    for (std::size_t i = 0; i < frames_.size(); ++i) {
        auto const& frame = frames_[i];
        std::format_to(std::back_inserter(output), "\n[{}] {:#x}", i, frame.address);
        if (frame.module == std::numeric_limits<std::size_t>::max())
            continue;
        auto const& image = modules_[frame.module];
        std::format_to(std::back_inserter(output), " {} +0x{:x}", image.path,
                       frame.address - image.base);

        // A plugin may have gone away between capture and first full rendering.
        Dl_info current{};
        if (!dladdr(reinterpret_cast<void const*>(frame.address), &current) ||
            reinterpret_cast<std::uintptr_t>(current.dli_fbase) != image.base ||
            !current.dli_fname || image.path != current.dli_fname || !current.dli_sname)
            continue;
        std::string_view symbol(current.dli_sname);
        output.push_back(' ');
        if (symbol.starts_with("_Z")) {
            std::unique_ptr<char, decltype(&std::free)> name(abi::__cxa_demangle(current.dli_sname,
                                                                                 nullptr, nullptr,
                                                                                 nullptr),
                                                             &std::free);
            if (name) {
                output.append(name.get());
                continue;
            }
        }
        output.append(symbol);
    }
    if (frames_.size() == STACK_LIMIT)
        output.append("\n[Stack Output Limit Reached]");
}

}  // namespace Star
