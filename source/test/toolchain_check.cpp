#include <version>
import std;
import star.resource_budget;
import star.simd;

#if defined(__cpp_exceptions) || defined(__cpp_rtti)
#error The toolchain check must use the engine ABI
#endif

#if STAR_EXPECTED_CXX_STANDARD == 26
static_assert(__cplusplus > 202302L);
static_assert(std::saturating_add(std::numeric_limits<unsigned>::max(), 1u) ==
              std::numeric_limits<unsigned>::max());
#else
static_assert(STAR_EXPECTED_CXX_STANDARD == 23 && __cplusplus == 202302L);
#endif

int main() {
    std::printf("C++%d __cplusplus=%ld clang=%s libc++=%d\n", STAR_EXPECTED_CXX_STANDARD,
                __cplusplus, __clang_version__, _LIBCPP_VERSION);
    std::puts(std::ranges::range<std::optional<double>> ? "optional range: available"
                                                        : "optional range: unavailable");
#if defined(__cpp_lib_senders) && __cpp_lib_senders >= 202406L
    auto result = std::this_thread::sync_wait(std::execution::just(42));
    if (!result || std::get<0>(*result) != 42)
        return 1;
    std::puts("std::execution senders: available");
#else
    std::puts("std::execution senders: not advertised");
#endif
    std::array<float, 5> values{-1, 0, 1, 2, 3};
    auto lanes = Star::simd::load(std::span(values).subspan<1, 4>());
    if (!Star::simd::any(lanes > 2.f) || Star::simd::any(lanes > 3.f) ||
        (lanes * 2.f + lanes)[1] != 3.f)
        return 1;
    std::printf("std::simd: %s; native 128-bit: %s\n",
                Star::simd::STANDARD ? "available" : "not advertised",
                Star::simd::NATIVE_128 ? "yes" : "no");

    // A stop may arrive before callback registration. Either ordering must
    // release the worker and retire its reservation exactly once.
    Star::ResourceLedger ledger;
    std::jthread worker([&](std::stop_token stop) {
        ledger.add({.textureBytes = 4096, .hits = 3, .misses = 1});
        std::binary_semaphore cancelled{0};
        std::stop_callback release(stop, [&] {
            ledger.remove({.textureBytes = 4096});
            cancelled.release();
        });
        cancelled.acquire();
    });
    worker.request_stop();
    worker.join();
    auto usage = ledger.usage();
    if (usage.textureBytes != 0 || usage.hit_rate() != 0.75) {
        std::puts("Resource accounting failed after cancellation");
        return 1;
    }
    return 0;
}
