#ifndef STAR_COPYPROF
#include <mimalloc.h>
#endif

import std;
import star.memory;
import star.performance;

namespace Star {

static inline void count_allocation() noexcept {
    if (performance::ENABLED) [[unlikely]]
        ++performance::gAllocations;
}

// CopyProf attributes owned bytes at intercepted allocation and free calls.
// Direct mimalloc calls would hide both the bytes and writes to copied storage.
static void* reallocate(void* ptr, std::size_t size) noexcept {
    count_allocation();
#ifdef STAR_COPYPROF
    return std::realloc(ptr, size);
#else
    // A migrated allocation may be this thread's first allocator operation.
    auto heap = mi_theap_get_default();
    return heap ? mi_theap_realloc(heap, ptr, size) : nullptr;
#endif
}

static void free_storage(void* ptr, [[maybe_unused]] std::size_t size) noexcept {
#ifdef STAR_COPYPROF
    std::free(ptr);
#else
    mi_free_size(ptr, size);
#endif
}

void MemoryAllocation::SizedFree::operator()(char* allocation) const noexcept {
    free_storage(allocation, capacity);
}

bool MemoryAllocation::resize(std::size_t size) noexcept {
    if (size == this->size())
        return true;
    if (size == 0) {
        bytes_.reset();
        bytes_.get_deleter().capacity = 0;
        return true;
    }
    auto previous = bytes_.release();
#ifdef STAR_COPYPROF
    auto allocated = reallocate(previous, size);
#else
    if (!previous)
        count_allocation();
    auto allocated = previous ? reallocate(previous, size) : mi_malloc(size);
#endif
    if (!allocated) {
        bytes_.reset(previous);
        return false;
    }
    bytes_.get_deleter().capacity = size;
    bytes_.reset(static_cast<char*>(allocated));
    return true;
}

void* reallocate_lua_storage(void*, void* ptr, std::size_t oldSize, std::size_t newSize) noexcept {
    if (newSize != 0)
        return reallocate(ptr, newSize);
    free_storage(ptr, oldSize);
    return nullptr;
}

}  // namespace Star

// These diagnostic runtimes need their own C++ allocation interceptors.
#if !__has_feature(thread_sanitizer) && !defined(STAR_COPYPROF)
namespace {

// Keep the engine's fail-fast policy without relying on mi_new's exception or
// new-handler configuration. The nothrow overloads deliberately return null.
void* require_allocation(void* ptr) noexcept {
    Star::count_allocation();
    if (!ptr)
        std::terminate();
    return ptr;
}

}  // namespace

// Replacement operators must be non-inline and defined in global scope.
void* operator new(std::size_t size) {
    return require_allocation(mi_malloc(size));
}

void* operator new[](std::size_t size) {
    return require_allocation(mi_malloc(size));
}

void* operator new(std::size_t size, std::nothrow_t const&) noexcept {
    Star::count_allocation();
    return mi_malloc(size);
}

void* operator new[](std::size_t size, std::nothrow_t const&) noexcept {
    Star::count_allocation();
    return mi_malloc(size);
}

void* operator new(std::size_t size, std::align_val_t alignment) {
    return require_allocation(mi_malloc_aligned(size, static_cast<std::size_t>(alignment)));
}

void* operator new[](std::size_t size, std::align_val_t alignment) {
    return require_allocation(mi_malloc_aligned(size, static_cast<std::size_t>(alignment)));
}

void* operator new(std::size_t size, std::align_val_t alignment, std::nothrow_t const&) noexcept {
    Star::count_allocation();
    return mi_malloc_aligned(size, static_cast<std::size_t>(alignment));
}

void* operator new[](std::size_t size, std::align_val_t alignment, std::nothrow_t const&) noexcept {
    Star::count_allocation();
    return mi_malloc_aligned(size, static_cast<std::size_t>(alignment));
}

void operator delete(void* ptr) noexcept {
    mi_free(ptr);
}

void operator delete[](void* ptr) noexcept {
    mi_free(ptr);
}

void operator delete(void* ptr, std::nothrow_t const&) noexcept {
    mi_free(ptr);
}

void operator delete[](void* ptr, std::nothrow_t const&) noexcept {
    mi_free(ptr);
}

void operator delete(void* ptr, std::size_t size) noexcept {
    mi_free_size(ptr, size);
}

void operator delete[](void* ptr, std::size_t size) noexcept {
    mi_free_size(ptr, size);
}

void operator delete(void* ptr, std::align_val_t alignment) noexcept {
    mi_free_aligned(ptr, static_cast<std::size_t>(alignment));
}

void operator delete[](void* ptr, std::align_val_t alignment) noexcept {
    mi_free_aligned(ptr, static_cast<std::size_t>(alignment));
}

void operator delete(void* ptr, std::size_t size, std::align_val_t alignment) noexcept {
    mi_free_size_aligned(ptr, size, static_cast<std::size_t>(alignment));
}

void operator delete[](void* ptr, std::size_t size, std::align_val_t alignment) noexcept {
    mi_free_size_aligned(ptr, size, static_cast<std::size_t>(alignment));
}

void operator delete(void* ptr, std::align_val_t alignment, std::nothrow_t const&) noexcept {
    mi_free_aligned(ptr, static_cast<std::size_t>(alignment));
}

void operator delete[](void* ptr, std::align_val_t alignment, std::nothrow_t const&) noexcept {
    mi_free_aligned(ptr, static_cast<std::size_t>(alignment));
}
#endif
