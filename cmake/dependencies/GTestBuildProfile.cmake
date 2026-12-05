# Use as CMAKE_PROJECT_googletest-distribution_INCLUDE when configuring the
# package with the engine's xclang toolchain. Upstream sets -fexceptions in
# the library targets' COMPILE_FLAGS, after CMAKE_CXX_FLAGS on the command line.
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

function(star_gtest_build_profile)
  target_compile_options(gtest PRIVATE -fno-rtti -fno-exceptions)
  target_compile_options(gtest_main PRIVATE -fno-rtti -fno-exceptions)
  if(TARGET gmock)
    target_compile_options(gmock PRIVATE -fno-rtti -fno-exceptions)
    target_compile_options(gmock_main PRIVATE -fno-rtti -fno-exceptions)
  endif()
endfunction()

cmake_language(DEFER CALL star_gtest_build_profile)
