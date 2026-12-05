#include <winsock2.h>
#include <windows.h>
#include <dbghelp.h>

import std;
import star.format;
import star.text_formatter;
import star.native_runtime;
import star.native_stack;
import star.windows_dump;

namespace Star {

// DbgHelp is process-native and not thread-safe. Its lock must remain usable
// through entry-point teardown without a dynamically initialized global owner.
struct DbgHelpLock {
    void lock() {
        AcquireSRWLockExclusive(&nativeLock);
    }

    bool try_lock() noexcept {
        return TryAcquireSRWLockExclusive(&nativeLock);
    }

    void unlock() {
        ReleaseSRWLockExclusive(&nativeLock);
    }

    SRWLOCK nativeLock = SRWLOCK_INIT;
};
static_assert(std::is_trivially_destructible_v<DbgHelpLock>);
static constinit DbgHelpLock gDbgHelpLock;
// Protected by gDbgHelpLock; overlapping explicit owners share one session.
static constinit std::size_t gDiagnosticsOwners = 0;

bool try_write_minidump(DWORD threadId, EXCEPTION_POINTERS& exception) noexcept {
    // The interrupted thread could itself hold this lock. Never wait on it.
    std::unique_lock lock(gDbgHelpLock, std::try_to_lock);
    if (!lock)
        return false;
    auto file = CreateFileW(L"starbound.dmp", GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    MINIDUMP_EXCEPTION_INFORMATION info{threadId, &exception, FALSE};
    auto written = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file,
                                     MiniDumpNormal, &info, nullptr, nullptr);
    return CloseHandle(file) && written;
}

std::expected<NativeRuntime, StarException> NativeRuntime::create(StandardStreams streams) {
    if (streams == StandardStreams::Optional) {
        auto prepared = prepare_standard_streams_();
        if (!prepared)
            return std::unexpected(std::move(prepared.error()));
    }
    WSADATA wsaData;
    auto status = WSAStartup(MAKEWORD(2, 2), &wsaData);
    if (status != 0)
        return std::unexpected(StarException(Star::format("WSAStartup failed: {}", status), false));

    std::optional<DWORD> symbolError;
    {
        std::lock_guard lock(gDbgHelpLock);
        if (gDiagnosticsOwners == 0) {
            DWORD options = SymGetOptions();
            SymSetOptions(options | SYMOPT_LOAD_LINES);
            if (!SymInitialize(GetCurrentProcess(), nullptr, TRUE))
                symbolError = GetLastError();
        }
        if (!symbolError)
            ++gDiagnosticsOwners;
    }
    if (symbolError) {
        WSACleanup();
        return std::unexpected(
            StarException(Star::format("SymInitialize failed: {}", *symbolError), false));
    }
    return std::expected<NativeRuntime, StarException>(std::in_place, ConstructionKey{});
}

NativeRuntime::~NativeRuntime() {
    {
        std::lock_guard lock(gDbgHelpLock);
        if (--gDiagnosticsOwners == 0)
            SymCleanup(GetCurrentProcess());
    }
    WSACleanup();
}

// A temporary, balanced reference protects only the module containing this
// address while its identity is read. Diagnostics never pin a DLL for their
// lifetime and never release a borrowed module handle.
struct FreeModule {
    void operator()(HMODULE module) const noexcept {
        FreeLibrary(module);
    }
};
using ModuleReference = std::unique_ptr<std::remove_pointer_t<HMODULE>, FreeModule>;

static ModuleReference reference_module(std::uintptr_t address) {
    ModuleReference module;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                            reinterpret_cast<LPCWSTR>(address), std::out_ptr(module)))
        return {};
    return module;
}

NativeStack::Module NativeStack::describe_module_(std::uintptr_t base) {
    auto const& dos = *reinterpret_cast<IMAGE_DOS_HEADER const*>(base);
    auto const& headers = *reinterpret_cast<IMAGE_NT_HEADERS const*>(base + dos.e_lfanew);
    std::array<wchar_t, 32768> path;
    auto length = GetModuleFileNameW(reinterpret_cast<HMODULE>(base), path.data(),
                                     static_cast<DWORD>(path.size()));
    return {base, headers.OptionalHeader.SizeOfImage, headers.FileHeader.TimeDateStamp,
            length && length < path.size() ? std::wstring(path.data(), length) : std::wstring()};
}

static std::string module_path_utf8(std::wstring const& path) {
    if (path.empty())
        return {};
    auto length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, path.data(),
                                      static_cast<int>(path.size()), nullptr, 0, nullptr, nullptr);
    if (!length) {
        // Windows paths may contain unpaired UTF-16 units. Retain those units
        // explicitly instead of replacing or dropping the captured module name.
        TextBuffer escaped;
        for (wchar_t unit : path)
            std::format_to(std::back_inserter(escaped), "\\u{:04x}",
                           static_cast<unsigned int>(unit));
        return std::move(escaped).str();
    }
    std::string result(length, '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, path.data(), static_cast<int>(path.size()),
                        result.data(), length, nullptr, nullptr);
    return result;
}

NativeStack NativeStack::capture() {
    std::array<void*, STACK_LIMIT> addresses;
    auto count =
        CaptureStackBackTrace(1, static_cast<DWORD>(addresses.size()), addresses.data(), nullptr);
    NativeStack stack;
    stack.frames_.reserve(count);
    for (USHORT i = 0; i < count; ++i) {
        auto address = reinterpret_cast<std::uintptr_t>(addresses[i]);
        auto index = std::numeric_limits<std::size_t>::max();
        if (auto reference = reference_module(address)) {
            auto base = reinterpret_cast<std::uintptr_t>(reference.get());
            auto found = std::ranges::find(stack.modules_, base, &Module::base);
            if (found == stack.modules_.end()) {
                index = stack.modules_.size();
                stack.modules_.push_back(describe_module_(base));
            } else {
                index = static_cast<std::size_t>(found - stack.modules_.begin());
            }
        }
        stack.frames_.push_back({address, index});
    }
    return stack;
}

void NativeStack::append_to(TextBuffer& output) const {
    struct CurrentModule {
        ModuleReference reference;
        std::string path;
        bool matches;
    };
    std::vector<CurrentModule> current;
    current.reserve(modules_.size());
    for (auto const& captured : modules_) {
        auto reference = reference_module(captured.base);
        auto matches = reference && !captured.path.empty() &&
                       reinterpret_cast<std::uintptr_t>(reference.get()) == captured.base &&
                       captured == describe_module_(captured.base);
        current.emplace_back(std::move(reference), module_path_utf8(captured.path), matches);
    }
    HANDLE process = GetCurrentProcess();
    // A last module reference can run DLL teardown. Declare the DbgHelp guard
    // after current so the guard is gone when those references are released.
    std::lock_guard lock(gDbgHelpLock);
    for (std::size_t i = 0; i < modules_.size(); ++i) {
        if (!current[i].matches || gDiagnosticsOwners == 0) {
            current[i].matches = false;
            continue;
        }
        auto const& captured = modules_[i];
        IMAGEHLP_MODULE64 symbolModule{};
        symbolModule.SizeOfStruct = sizeof(symbolModule);
        current[i].matches = SymGetModuleInfo64(process, captured.base, &symbolModule) &&
                             symbolModule.BaseOfImage == captured.base &&
                             symbolModule.ImageSize == captured.imageSize &&
                             symbolModule.TimeDateStamp == captured.timestamp;
    }
    for (std::size_t i = 0; i < frames_.size(); ++i) {
        auto const& frame = frames_[i];
        if (i)
            output.push_back('\n');
        std::format_to(std::back_inserter(output), "[{}] {:#x}", i, frame.address);
        if (frame.module == std::numeric_limits<std::size_t>::max())
            continue;
        auto const& captured = modules_[frame.module];
        std::format_to(std::back_inserter(output),
                       " {} +0x{:x} (image size 0x{:x}, timestamp 0x{:x})",
                       current[frame.module].path, frame.address - captured.base,
                       captured.imageSize, captured.timestamp);
        if (!current[frame.module].matches)
            continue;
        IMAGEHLP_LINE64 line{};
        line.SizeOfStruct = sizeof(line);
        DWORD displacement = 0;
        if (SymGetLineFromAddr64(process, frame.address, &displacement, &line) && line.FileName &&
            *line.FileName) {
            std::string_view file(line.FileName);
            auto slash = file.find_last_of("\\/");
            if (slash != std::string_view::npos)
                file.remove_prefix(slash + 1);
            std::format_to(std::back_inserter(output), " ({}:{})", file, line.LineNumber);
        }
        SYMBOL_INFO_PACKAGE symbol{};
        symbol.si.SizeOfStruct = sizeof(SYMBOL_INFO);
        symbol.si.MaxNameLen = MAX_SYM_NAME;
        if (SymFromAddr(process, frame.address, nullptr, &symbol.si))
            std::format_to(std::back_inserter(output), " {}",
                           std::string_view(symbol.si.Name, symbol.si.NameLen));
    }
    if (frames_.size() == STACK_LIMIT)
        output.append("\n[Stack Output Limit Reached]");
}

}  // namespace Star
