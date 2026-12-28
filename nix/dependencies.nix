{
  pkgs,
  sanitizers ? false,
}:

let
  inherit (pkgs) lib;
  cc = pkgs.callPackage ./compiler.nix { inherit sanitizers; };
  stdenv = pkgs.overrideCC pkgs.stdenv cc;

  # ASan's instrumented libc++ is selected by the compiler wrapper. All C++
  # code in the executable must be instrumented with the same container ABI.
  instrument =
    package:
    package.overrideAttrs (old: {
      env = (old.env or { }) // {
        XCLANG_ROOT = cc.bundledRuntime;
      };
      # A fresh Nix build has no stale cache. Omit variables marked for removal
      # before CMake sees them, including the hook's obsolete registry option.
      cmakeFlags = lib.filter (flag: !(lib.hasPrefix "-U" flag)) (old.cmakeFlags or [ ]) ++ [
        (lib.cmakeBool "CMAKE_SKIP_BUILD_RPATH" false)
        (lib.cmakeFeature "CMAKE_BUILD_RPATH" (
          lib.makeLibraryPath ((old.buildInputs or [ ]) ++ (old.propagatedBuildInputs or [ ]))
        ))
      ];
      preConfigure =
        (import ./filter-cmake-variables.nix) (
          [ "CMAKE_EXPORT_NO_PACKAGE_REGISTRY" ]
          ++ map (lib.removePrefix "-U") (lib.filter (lib.hasPrefix "-U") (old.cmakeFlags or [ ]))
        )
        + lib.optionalString sanitizers ''
          export CFLAGS="''${CFLAGS-} -fsanitize=address,undefined"
          export CXXFLAGS="''${CXXFLAGS-} -fsanitize=address,undefined"
          export LDFLAGS="''${LDFLAGS-} -fsanitize=address,undefined"
        ''
        + (old.preConfigure or "");
    });

  # Match the vcpkg overlay without C malloc interposition or a second set of
  # global C++ operators (StarMemory owns those).
  mimalloc = instrument (
    (pkgs.mimalloc.override { inherit stdenv; }).overrideAttrs (old: {
      version = "3.7.3";
      src = old.src.override {
        hash = "sha256-2cRFNsg4HcFOGjC35hu8TKrJb36a/3j94n/WYGpLx1g=";
      };
      dontDisableStatic = true;
      # Keep optimization and all ASan pointer/padding checks, but do not mix
      # MI_DEBUG with Release's contradictory NDEBUG definition.
      cmakeBuildType = if sanitizers then "RelWithAsserts" else "Release";
      cmakeFlags =
        (old.cmakeFlags or [ ])
        ++ [
          # This is a C-only build with no package lookup.
          "-UCMAKE_CXX_COMPILER"
          "-UCMAKE_FIND_USE_PACKAGE_REGISTRY"
          "-UCMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY"
          (lib.cmakeBool "MI_BUILD_STATIC" true)
          (lib.cmakeBool "MI_BUILD_SHARED" false)
          (lib.cmakeBool "MI_BUILD_OBJECT" false)
          (lib.cmakeBool "MI_OVERRIDE" false)
          (lib.cmakeFeature "MI_USE_CXX" "OFF")
        ]
        # Tracking enables padding; validate pointers before reading that metadata.
        # Without MI_DEBUG, upstream's invalid-realloc API test corrupts free lists.
        ++ lib.optionals sanitizers [
          (lib.cmakeFeature "MI_TRACK" "ASAN")
          (lib.cmakeFeature "MI_DEBUG" "ON")
          (lib.cmakeFeature "CMAKE_C_FLAGS_RELWITHASSERTS" "-O3")
        ];
      # Upstream otherwise silently drops tracking if ASan headers are absent.
      # Poison/unpoison annotations cover access errors, not LSan registration
      # of individual allocations in mimalloc's private heaps.
      postPatch =
        (old.postPatch or "")
        + lib.optionalString sanitizers ''
          substituteInPlace CMakeLists.txt \
            --replace-fail \
              "message(WARNING \"Cannot find the 'sanitizer/asan_interface.h' -- install address sanitizer support first\")" \
              'message(FATAL_ERROR "Asterbound requires mimalloc ASan tracking; sanitizer/asan_interface.h is missing")'
          # 3.7.3 disables in-place growth under tracking. Give test-api the
          # same MI_TRACK_ENABLED definition as the allocator for its RSS check.
          substituteInPlace test/test-api.c \
            --replace-fail '#include "mimalloc/types.h"' \
              $'#include "mimalloc/types.h"\n#include "mimalloc/track.h"'
        '';
    })
  );

  # TSan must see cross-thread reuse of engine and Lua allocations. Upstream
  # expects a shared library for its TSan tests, but we only build the static
  # archive without malloc interposition. Test that same archive.
  tsanMimalloc = mimalloc.overrideAttrs (old: {
    cmakeFlags = old.cmakeFlags ++ [ (lib.cmakeBool "MI_DEBUG_TSAN" true) ];
    postPatch = old.postPatch + ''
      substituteInPlace CMakeLists.txt \
        --replace-fail 'if(MI_BUILD_STATIC AND NOT MI_DEBUG_TSAN)' 'if(MI_BUILD_STATIC)'
    '';
  });

  # The pinned nixpkgs still uses 0.8.3 and its cmake_unofficial directory.
  xxhash = pkgs.xxhash.overrideAttrs (old: {
    version = "0.8.4";
    src = old.src.override {
      hash = "sha256-YbWK23lU2/DiKQFPWioMHLgEt8vBtDpjBakT9ds3XpI=";
    };
    cmakeDir = "../build/cmake";
  });

  zstd = pkgs.zstd.overrideAttrs (old: {
    version = "1.6.0";
    src = old.src.override {
      owner = "meta";
      hash = "sha256-bzIcrgp7uYeJ+LEv6Nb9Nd41jGfJvUvDZ0nxQBu5Tvo=";
    };
    # The manual fix is upstream. Keep nixpkgs' shared-only test build
    # pointed at the relocated CMake guard.
    patches = lib.filter (patch: baseNameOf patch != "man-fix.patch") old.patches;
    postPatch =
      builtins.replaceStrings
        [ "build/cmake/CMakeLists.txt" "You need to build static library to build tests" ]
        [ "build/cmake/CMakeModules/ZstdBuild.cmake" "Static library required to build test suite" ]
        old.postPatch;
  });

  curl = (pkgs.curl.override { inherit zstd; }).overrideAttrs (
    final: _: {
      version = "8.24.0";
      src = pkgs.fetchurl {
        url = "https://curl.se/download/curl-${final.version}.tar.xz";
        hash = "sha256-/CGGgXo5ZsyZVn2l1yhLzV7QU41lSmNPZm6+7uvksXQ=";
      };
    }
  );

  libsodium = pkgs.libsodium.overrideAttrs (
    final: old: {
      version = "1.0.23";
      src = old.src.override {
        rev = "${final.version}-RELEASE";
        hash = "sha256-qeM6bRDaLWCpTqdBOnBSSYFnekpflrivI4Knvo31MtQ=";
      };
    }
  );

  libjpeg_turbo = pkgs.libjpeg_turbo.overrideAttrs (old: {
    version = "3.2.2";
    src = old.src.override {
      hash = "sha256-/SNCLFh9YsEfT5cVEIMbk2M8quj2AtWT3xDDtYfKi+c=";
    };
    nativeBuildInputs = old.nativeBuildInputs ++ [ pkgs.pkg-config ];
    buildInputs = (old.buildInputs or [ ]) ++ [
      pkgs.libspng
      pkgs.zlib
    ];
    cmakeFlags = old.cmakeFlags ++ [ (lib.cmakeBool "WITH_SYSTEM_SPNG" true) ];
  });

  # Test helpers have C++ interfaces too; using nixpkgs' shared gtest here
  # would introduce a second, incompatible C++ runtime into dependency tests.
  gtest = instrument (
    (pkgs.gtest.override {
      inherit stdenv;
      static = true;
    }).overrideAttrs
      (old: {
        # GoogleTest uses gtest_build_tests, not CTest's BUILD_TESTING.
        cmakeFlags = (old.cmakeFlags or [ ]) ++ [ "-UBUILD_TESTING" ];
      })
  );
  # Keep third-party checks on their existing package. Only Asterbound tests
  # need the engine's no-RTTI/no-exception C++ ABI.
  asterboundGtest = gtest.overrideAttrs (old: {
    cmakeFlags = old.cmakeFlags ++ [
      (lib.cmakeFeature "CMAKE_PROJECT_googletest-distribution_INCLUDE" "${
        ../cmake/dependencies/GTestBuildProfile.cmake
      }")
    ];
  });
  gbenchmark = instrument (
    (pkgs.gbenchmark.override { inherit stdenv gtest; }).overrideAttrs (old: {
      version = "1.10.0";
      src = old.src.override {
        hash = "sha256-yJzrkJxJUtCXmBJK474mu4MHJTT6ZnNnBRNwuCkRHEo=";
      };
      # 1.10.0 includes nixpkgs' locale portability fix (#2219).
      patches = [ ];
      # The structured environment is sourced before LOCALE_ARCHIVE is set.
      # Enter the build in C locale and select the test locale after setup.
      env = (old.env or { }) // {
        LANG = "C";
        LC_ALL = "C";
      };
      preCheck =
        (old.preCheck or "")
        + lib.optionalString stdenv.hostPlatform.isGnu ''
          export LANG=en_US.UTF-8 LC_ALL=en_US.UTF-8
        '';
      cmakeFlags = (old.cmakeFlags or [ ]) ++ [
        "-UCMAKE_C_COMPILER"
        (lib.cmakeBool "BUILD_SHARED_LIBS" false)
        # Remove compiler-instruction snapshots; retain all behavioral tests.
        (lib.cmakeBool "BENCHMARK_ENABLE_ASSEMBLY_TESTS" false)
      ];
    })
  );
  abseil-cpp = instrument (
    (pkgs.abseil-cpp_202601.override {
      inherit stdenv gtest;
      static = true;
      cxxStandard = "20";
    }).overrideAttrs
      (old: {
        version = "20260817.0";
        src = old.src.override {
          hash = "sha256-CEtLO4il9/jk+bFDDV0rXeX1OkirA0u6nxrSiWq0NPM=";
        };
        cmakeFlags = (old.cmakeFlags or [ ]) ++ [ "-UCMAKE_C_COMPILER" ];
      })
  );

  re2 = instrument (
    (pkgs.re2.override { inherit stdenv abseil-cpp; }).overrideAttrs (old: {
      version = "2026-12-08";
      src = old.src.override {
        hash = "sha256-Tuvh+nslBPM40lTozwyCaqgbb7lNCwgEsMfspcF1a6w=";
      };
      buildInputs = [ gtest ];
      propagatedBuildInputs = [ abseil-cpp ];
      # Match vcpkg's built-in Unicode tables. RE2_BUILD_TESTING also builds benchmarks.
      cmakeFlags = [
        (lib.cmakeBool "BUILD_SHARED_LIBS" false)
        (lib.cmakeBool "RE2_USE_ICU" false)
        (lib.cmakeBool "RE2_BUILD_TESTING" false)
        (lib.cmakeBool "RE2_TEST" true)
        (lib.cmakeBool "RE2_BENCHMARK" false)
        "-UCMAKE_C_COMPILER"
      ];
    })
  );

  # The loader and registry headers publish matching SDK tags.
  vulkanSdk =
    package: hash:
    package.overrideAttrs (old: {
      version = "1.4.370.0";
      src = old.src.override { inherit hash; };
    });
  vulkan-headers = vulkanSdk pkgs.vulkan-headers "sha256-TSuaPO0mOFKH3CsXvLXvQLEL9bK8yF5yy3RRyqdnS6E=";
  vulkan-loader = vulkanSdk (pkgs.vulkan-loader.override {
    inherit vulkan-headers;
  }) "sha256-vfaJ3dZDLlga3t332cl3K9HK69S9JrnX4CyBQrVqxAg=";
  vulkan-memory-allocator = pkgs.vulkan-memory-allocator.overrideAttrs (old: {
    version = "3.5.0";
    src = old.src.override {
      hash = "sha256-MQg4Bzqj6lLz6W7sRmjC3gxtddWlwEPsED+2Dwk8KII=";
    };
  });
  spirv-headers = vulkanSdk pkgs.spirv-headers "sha256-AH5QBePLpAaGarK1U8asI/MNkiNeNeJLb+0SEQVGvmE=";

  # Runtime shader compilation crosses shaderc's C API, but its implementation
  # and every transitive C++ archive still use our private libc++/ASan ABI.
  spirv-tools = instrument (
    (pkgs.spirv-tools.override { inherit stdenv spirv-headers; }).overrideAttrs (old: {
      # glslang known_good.json and shaderc DEPS: SDK plus AMDX validation (#7042).
      version = spirv-headers.version;
      src = old.src.override {
        rev = "bae21b0eccf2959ae63addd37723403a30eb1070";
        hash = "sha256-D4di66nwGQBrwFf6HTeECn6OtYYVm5OxnQaavnPtQbA=";
      };
      cmakeFlags = (old.cmakeFlags or [ ]) ++ [
        (lib.cmakeBool "BUILD_SHARED_LIBS" false)
        (lib.cmakeBool "SPIRV_TOOLS_BUILD_STATIC" true)
        (lib.cmakeBool "SPIRV_SKIP_TESTS" true)
        (lib.cmakeBool "SPIRV_SKIP_EXECUTABLES" true)
        "-UBUILD_TESTING"
      ];
    })
  );
  glslang = instrument (
    (pkgs.glslang.override {
      inherit
        stdenv
        spirv-headers
        spirv-tools
        gtest
        ;
    }).overrideAttrs
      (old: {
        version = "16.7.0";
        src = old.src.override {
          hash = "sha256-GT5ZT2KynPbJq+GWaPyD1bcpZuKhyVDd/JpDYNYOyls=";
        };
        cmakeFlags = (old.cmakeFlags or [ ]) ++ [
          (lib.cmakeBool "BUILD_SHARED_LIBS" false)
          "-UBUILD_TESTING"
        ];
      })
  );
  shaderc = instrument (
    (pkgs.shaderc.override { inherit stdenv glslang spirv-tools; }).overrideAttrs (old: {
      version = "2026.5";
      src = old.src.override {
        hash = "sha256-GlBJxI6fRTlxG8AlE86XfFQw7eQf4wtMdv4vpxZxMNA=";
      };
      propagatedBuildInputs = (old.propagatedBuildInputs or [ ]) ++ [ spirv-tools ];
      cmakeFlags = (old.cmakeFlags or [ ]) ++ [
        (lib.cmakeBool "BUILD_SHARED_LIBS" false)
        "-UBUILD_TESTING"
      ];
      # The unvendored Nix build must use the installed namespaced glslang
      # targets and explicitly select SPIRV-Tools' static target.
      postPatch = (old.postPatch or "") + ''
            # The release tag still says rc1, so write_pkg_config selects 2026.4.
            substituteInPlace CHANGES --replace-fail 'v2026.5-rc1 ' 'v2026.5 '
            substituteInPlace libshaderc/CMakeLists.txt \
              --replace-fail '  glslang ''${CMAKE_THREAD_LIBS_INIT}' \
                '  glslang::glslang ''${CMAKE_THREAD_LIBS_INIT}' \
              --replace-fail '  SPIRV # from glslang' '  glslang::SPIRV # from glslang' \
              --replace-fail $'  SPIRV-Tools\n' $'  SPIRV-Tools-static\n'
            substituteInPlace libshaderc_util/CMakeLists.txt \
              --replace-fail '  glslang SPIRV' '  glslang::glslang glslang::SPIRV'
            # Imported static targets have no TARGET_OBJECTS; keep those archives
            # external and let the application link the exported dependency graph.
            substituteInPlace cmake/utils.cmake \
              --replace-fail 'if ("''${libtype}" STREQUAL "STATIC_LIBRARY")' \
                'get_target_property(is_imported ''${target} IMPORTED)
        if ("''${libtype}" STREQUAL "STATIC_LIBRARY" AND NOT is_imported)'
      '';
    })
  );

  # Vendor SDKs only cross C interfaces. Discord's prebuilt ELF needs
  # libgcc_s.so.1 (not libstdc++.so.6); this runtime-only output is deliberately
  # separate from the selected compiler and never used to build C++ code.
  sdkRuntime = pkgs.gcc.cc.lib;
in
{
  inherit
    cc
    stdenv
    instrument
    mimalloc
    tsanMimalloc
    xxhash
    zstd
    curl
    libsodium
    libjpeg_turbo
    gtest
    asterboundGtest
    gbenchmark
    abseil-cpp
    re2
    vulkan-headers
    vulkan-loader
    vulkan-memory-allocator
    spirv-tools
    glslang
    shaderc
    sdkRuntime
    ;
}
