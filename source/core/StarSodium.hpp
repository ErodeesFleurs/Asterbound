#pragma once

#include <sodium.h>

namespace Star::Detail {

static_assert(SODIUM_LIBRARY_VERSION_MAJOR > 26 ||
                  (SODIUM_LIBRARY_VERSION_MAJOR == 26 && SODIUM_LIBRARY_VERSION_MINOR >= 3),
              "Ed25519 subgroup validation requires libsodium 1.0.21 or newer.");

inline bool sodium_ready() noexcept {
    // The same SONAME can cover older releases with incomplete subgroup checks.
    static bool const ready = [] {
        auto major = sodium_library_version_major();
        auto minor = sodium_library_version_minor();
        return (major > 26 || (major == 26 && minor >= 3)) && sodium_init() >= 0;
    }();
    return ready;
}

}  // namespace Star::Detail
