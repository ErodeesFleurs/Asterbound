module;
#include "gtest/gtest.h"

export module star.test_check;
import std;

export namespace Star {

bool test_check(bool passed, std::string_view message,
                std::source_location at = std::source_location::current()) {
    if (!passed)
        ADD_FAILURE_AT(at.file_name(), static_cast<int>(at.line())) << message;
    return passed;
}

}  // namespace Star
