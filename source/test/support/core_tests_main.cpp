#include "gtest/gtest.h"

import star.native_runtime;

int main(int argc, char** argv) {
    auto nativeRuntime = Star::NativeRuntime::create();
    if (!nativeRuntime)
        return 1;
    testing::InitGoogleTest(&argc, argv);
    int res = RUN_ALL_TESTS();
    return res;
}
