{
  lib,
  stdenv,
  stdenvNoCC,
  fetchFromGitHub,
  fetchurl,
  gtk3,
  zenity,
  wrapGAppsHook3,
  wrapGAppsHook4,
  callPackage,
  cmake,
  ninja,
  python3,
  pkg-config,
  autoPatchelfHook,
  zlib-ng,
  dependencies,
  libspng,
  zlib,
  libwebp,
  freetype,
  libogg,
  libvorbis,
  libopus,
  sdl3,
  # This repository's source tree; the CMake layout expects the repository root
  # (source/CMakeLists.txt is configured through `cmakeDir`).
  src,
  # Recorded into the built-in version string (shown in logs and the window
  # title); normally the git revision the tree was built from.
  sourceIdentifier ? "unknown",
  guiSupport ? true,
  steamSupport ? guiSupport && stdenv.hostPlatform.isx86_64,
  discordSupport ? false,
  discordApplicationId ? null,
  withTests ? true,
  withBenchmarks ? false,
  # Build with AddressSanitizer + UndefinedBehaviorSanitizer.  The checkPhase
  # then fails on the first report, so `nix build .#sanitized` is a hard gate
  # for undefined behaviour in the code the tests cover; the game_tests sweep
  # runs through `nix run .#sanitized-tests`.
  sanitizers ? false,
  threadSanitizer ? false,
  copyProf ? false,
  # Build with the project's own assertions live.  RelWithAsserts leaves NDEBUG
  # undefined, so starAssert and the debug_enabled code paths actually execute in
  # the checkPhase and in `nix run .#asserts-tests`; the shipped configurations
  # all define NDEBUG, so nothing else ever runs them.
  asserts ? false,
}:

let
  mimalloc = if threadSanitizer then dependencies.tsanMimalloc else dependencies.mimalloc;
  inherit (dependencies)
    xxhash
    zstd
    curl
    libsodium
    libjpeg_turbo
    re2
    vulkan-headers
    vulkan-loader
    vulkan-memory-allocator
    sdkRuntime
    ;
  version = (builtins.fromJSON (builtins.readFile ../version.json)).version;
  validDiscordApplicationId =
    builtins.isString discordApplicationId
    && builtins.match "[1-9][0-9]*" discordApplicationId != null
    && (
      builtins.stringLength discordApplicationId < 19
      || (
        builtins.stringLength discordApplicationId == 19
        && builtins.lessThan discordApplicationId "9223372036854775808"
      )
    );
  sdkExtension = stdenv.hostPlatform.extensions.sharedLibrary;
  luaMetadata = builtins.fromJSON (builtins.readFile ../cmake/dependencies/lua.json);
  luaRevision = builtins.elemAt (builtins.match "https://github.com/lua/lua/archive/([0-9a-f]{40})\\.tar\\.gz" luaMetadata.url) 0;
  # Isolate the patch's store identity from unrelated edits to the flake source.
  luaPatch = builtins.path {
    path = ../cmake/patches/lua-asterbound.patch;
    name = "asterbound-lua.patch";
  };
  # Fetch and patch sources only: the project's compiler builds the Lua target,
  # including sanitizer instrumentation, rather than linking a separate package.
  luaSource = stdenvNoCC.mkDerivation {
    pname = "asterbound-lua-source";
    version = luaMetadata.version;
    src = fetchFromGitHub {
      owner = "lua";
      repo = "lua";
      rev = luaRevision;
      hash = "sha256-Sml/XrEMBC6uxLmq7EW84YSIcK52qLIngCNQNvzax5E=";
    };
    patches = [ luaPatch ];
    strictDeps = true;
    dontConfigure = true;
    dontBuild = true;
    dontFixup = true;
    installPhase = ''
      runHook preInstall
      mkdir -p "$out"
      cp -R . "$out/"
      runHook postInstall
    '';
  };
  # SDL calls Zenity for Wayland message boxes and as a file portal fallback.
  # Reuse libdecor's GTK3 instead of pulling in GTK4 and libadwaita too.
  sdlZenity = zenity.overrideAttrs (old: {
    version = "3.44.4";
    src = fetchurl {
      url = "https://download.gnome.org/sources/zenity/3.44/zenity-3.44.4.tar.xz";
      hash = "sha256-8aTJWPTUED9kRFfkQP1L2Gz4sFAums4GACyY42zYShg=";
    };
    # The helper installs no hicolor icons and needs no desktop help browser.
    postPatch = ''
      substituteInPlace meson.build \
        --replace-fail "subdir('help')" "" \
        --replace-fail "gtk_update_icon_cache: true" "gtk_update_icon_cache: false"
    '';
    buildInputs = [ gtk3 ];
    nativeBuildInputs = lib.remove wrapGAppsHook4 old.nativeBuildInputs ++ [ wrapGAppsHook3 ];
  });
  # Nixpkgs' SDL recipe requires its GL option to select Wayland. The SDL
  # source patch lets Wayland build without an EGL implementation.
  patchedSdl3 =
    (sdl3.override {
      inherit vulkan-headers vulkan-loader;
      zenity = sdlZenity;
      openglSupport = true;
      libGL = null;
      drmSupport = false;
    }).overrideAttrs
      (old: {
        version = "3.4.22";
        src = old.src.override {
          hash = "sha256-v7vWXKpKV8m0hH7bZOZbFU2YA7Z9meNLlZVTI7Isyho=";
        };
        buildInputs = lib.remove null old.buildInputs;
        patches = (old.patches or [ ]) ++ [ ../ports/sdl3/wayland-without-egl.patch ];
        cmakeFlags = lib.remove (lib.cmakeBool "SDL_OPENGL" true) old.cmakeFlags ++ [
          (lib.cmakeBool "SDL_OPENGL" false)
          (lib.cmakeBool "SDL_OPENGLES" false)
        ];
        preConfigure =
          (import ./filter-cmake-variables.nix) [
            "CMAKE_CXX_COMPILER"
            "CMAKE_EXPORT_NO_PACKAGE_REGISTRY"
            "SDL_UNIX_CONSOLE_BUILD"
          ]
          + (old.preConfigure or "");
      });
  imgui = dependencies.instrument (
    callPackage ./imgui.nix {
      inherit stdenv vulkan-headers vulkan-loader;
      sdl3 = patchedSdl3;
    }
  );

  # Optional prebuilt Steam/Discord SDKs, vendored under lib/linux in the
  # repository.  They are unfree redistribution-wise and x86_64 only, hence the
  # asserts below; they need patchelf'ing because they are prebuilt binaries.
  sdkInput =
    relative:
    builtins.path {
      path = "${src}/lib/linux/${relative}";
      name = baseNameOf relative;
    };
  sdks = stdenvNoCC.mkDerivation {
    pname = "asterbound-sdks";
    inherit version;
    dontUnpack = true;
    dontConfigure = true;
    dontBuild = true;
    strictDeps = true;
    nativeBuildInputs = [ autoPatchelfHook ];
    # Only Discord's vendor ELF needs the system libgcc_s runtime. The SDKs
    # expose C APIs; this is not a compiler or a C++ build dependency.
    buildInputs = lib.optional discordSupport sdkRuntime;
    installPhase = ''
      runHook preInstall
      mkdir -p "$out/lib"
    ''
    + lib.optionalString steamSupport ''
      install -m755 ${sdkInput "libsteam_api${sdkExtension}"} "$out/lib/libsteam_api${sdkExtension}"
      mkdir -p "$out/include"
      cp -r ${sdkInput "include/steam"} "$out/include/steam"
    ''
    + lib.optionalString discordSupport ''
      install -m755 ${sdkInput "libdiscord_game_sdk${sdkExtension}"} "$out/lib/libdiscord_game_sdk${sdkExtension}"
    ''
    + ''
      runHook postInstall
    '';
    meta = {
      description = "Steam and Discord game SDKs vendored in the Asterbound repository";
      license = lib.licenses.unfree;
      platforms = [ "x86_64-linux" ];
    };
  };

  # Everything upstream drops into dist/. Asterbound's client and server need
  # assets, so they are launched through nix/launcher.sh instead of being
  # exposed directly.
  wrapped = [ "asterbound_server" ] ++ lib.optional guiSupport "asterbound";
  plain = [
    "asset_packer"
    "asset_unpacker"
    "btree_repacker"
    "dump_versioned_json"
    "json_tool"
    "make_versioned_json"
  ]
  ++ lib.optional guiSupport "json_editor"
  ++ lib.optional (guiSupport && steamSupport) "mod_uploader"
  ++ lib.optionals withTests [
    "core_tests"
    "fixed_scheduler_tests"
    "game_logic_tests"
    "tcp_loopback_tests"
    "game_tests"
  ]
  ++ lib.optional (withTests && copyProf) "copyprof_test"
  ++ lib.optional (withTests && stdenv.hostPlatform.isLinux) "core_io_fault_tests"
  ++ lib.optionals (withTests && guiSupport) [
    "frontend_logic_tests"
    "frontend_tests"
  ]
  ++ lib.optionals withBenchmarks [
    "core_benchmarks"
    "json_benchmarks"
    "file_benchmarks"
    "io_benchmarks"
    "logging_benchmarks"
    "array_benchmarks"
    "algorithm_benchmarks"
    "optional_benchmarks"
    "hash_benchmarks"
    "flat_hash_benchmarks"
    "image_benchmarks"
    "lru_benchmarks"
    "list_benchmarks"
    "vector_benchmarks"
    "matrix3_benchmarks"
    "math_common_benchmarks"
    "set_benchmarks"
    "string_benchmarks"
    "format_benchmarks"
    "error_benchmarks"
    "unicode_benchmarks"
    "byte_array_benchmarks"
    "bytes_benchmarks"
    "line_benchmarks"
    "casting_benchmarks"
    "game_benchmarks"
    "ownership_benchmarks"
    "performance_benchmarks"
    "stress_benchmarks"
    "generation_benchmark"
    "world_replay"
    "worker_benchmarks"
    "allocator_benchmarks"
    "block_allocator_benchmarks"
  ]
  ++ lib.optionals (withBenchmarks && guiSupport) [
    "frontend_benchmarks"
    "tile_performance_benchmarks"
  ];
  distBinaries = plain ++ wrapped;
  # C ABI dependencies may remain shared. Give copied build-tree executables
  # a complete store RPATH, including indirect C-library dependencies, rather
  # than relying on a development shell's LD_LIBRARY_PATH.
  # Static C++ archives forward C-library dependencies through their dev
  # outputs. Select the real runtime output explicitly before making RPATHs.
  runtimeOutputs = inputs: map (package: package.lib or package.out) (lib.closePropagation inputs);
  coreInputs = [
    stdenv.cc.libc
    zlib-ng
    libspng
    freetype
    libogg
    libvorbis
    zstd
    libsodium
    re2
  ];
  coreRuntimePath = lib.makeLibraryPath (runtimeOutputs coreInputs);
  runtimeLibraries = runtimeOutputs (
    coreInputs
    ++ lib.optionals guiSupport [
      curl
      libjpeg_turbo
      libwebp
      patchedSdl3
      libopus
    ]
    ++ lib.optional guiSupport vulkan-loader
    ++ lib.optional (steamSupport || discordSupport) sdks
    ++ lib.optional discordSupport sdkRuntime
  );
in
assert lib.assertMsg (
  stdenv.hostPlatform.isLinux && stdenv.hostPlatform.is64bit
) "This flake only supports x86_64/aarch64 Linux.";
assert lib.assertMsg (
  stdenv.buildPlatform == stdenv.hostPlatform
) "Asterbound's build system does not support cross compilation here.";
assert lib.assertMsg (
  !(steamSupport || discordSupport) || stdenv.hostPlatform.isx86_64
) "The vendored Linux Steam/Discord SDK binaries are x86_64 only.";
assert lib.assertMsg (
  !discordSupport || validDiscordApplicationId
) "Discord support requires your own discordApplicationId (a positive decimal int64 string).";

assert lib.assertMsg (
  lib.count lib.id [
    sanitizers
    threadSanitizer
    copyProf
  ] <= 1
) "ASan, TSan and CopyProf require separate builds.";
stdenv.mkDerivation {
  pname =
    if copyProf then
      "asterbound-copyprof"
    else if threadSanitizer then
      "asterbound-tsan"
    else if sanitizers then
      "asterbound-sanitized"
    else
      "asterbound";
  inherit version src;
  ASTERBOUND_CORE_RPATH = coreRuntimePath;

  strictDeps = true;
  # The compiler wrapper supplies its bundled lld; no separate LLVM release.
  nativeBuildInputs = [
    cmake
    ninja
    pkg-config
  ];
  buildInputs =
    lib.optional (!copyProf) mimalloc
    ++ [
      zlib-ng
      libspng
      zlib # spng.pc requires zlib privately; the Nix package does not propagate it.
      freetype
      libogg
      libvorbis
      zstd
      xxhash
      libsodium
      re2
    ]
    ++ lib.optionals guiSupport [
      curl
      imgui
      libjpeg_turbo
      libwebp
      patchedSdl3
      libopus
    ]
    ++ lib.optionals guiSupport [
      vulkan-headers
      vulkan-loader
      vulkan-memory-allocator
      (lib.getDev dependencies.shaderc)
      (lib.getOutput "static" dependencies.shaderc)
      dependencies.glslang
      dependencies.spirv-tools
    ]
    ++ lib.optional (steamSupport || discordSupport) sdks
    ++ lib.optional withTests dependencies.asterboundGtest
    ++ lib.optional withBenchmarks dependencies.gbenchmark;

  # Append rather than replace the caller's compiler/linker flags. These are
  # compiler-driver options: NIX_LDFLAGS would pass them directly to ld.
  env.XCLANG_ROOT = stdenv.cc.bundledRuntime;
  dontStrip = copyProf;
  preConfigure =
    lib.optionalString (sanitizers || threadSanitizer) ''
      sanitizerFlags="-fsanitize=${if threadSanitizer then "thread" else "address,undefined"}"
      export CFLAGS="''${CFLAGS-} $sanitizerFlags"
      export CXXFLAGS="''${CXXFLAGS-} $sanitizerFlags"
      export LDFLAGS="''${LDFLAGS-} $sanitizerFlags"
    ''
    + lib.optionalString threadSanitizer ''
      # TSan must see both sides of libc++'s inline/out-of-line synchronization:
      # call_once publication and the final shared/weak control block release.
      for unit in call_once memory; do
        "$CXX" -std=c++26 -O1 -fPIC -fsanitize=thread -D_LIBCPP_BUILDING_LIBRARY \
          -c "$XCLANG_ROOT/libc++/src/libcxx/src/$unit.cpp" -o "$PWD/tsan-$unit.o"
      done
      cmakeFlagsArray+=("-DCMAKE_CXX_STANDARD_LIBRARIES=$PWD/tsan-call_once.o $PWD/tsan-memory.o")
    ''
    + lib.optionalString (threadSanitizer || copyProf) ''
      cmakeFlagsArray+=(
        "-DCMAKE_C_FLAGS_RELWITHDEBINFO=-O${if copyProf then "2" else "1"} -DNDEBUG -fno-omit-frame-pointer"
        "-DCMAKE_CXX_FLAGS_RELWITHDEBINFO=-O${if copyProf then "2" else "1"} -DNDEBUG -fno-omit-frame-pointer"
      )
    '';

  cmakeDir = "../source";
  # RelWithAsserts keeps optimization but omits NDEBUG, so starAssert and
  # debug_enabled remain live.
  cmakeBuildType = if asserts then "RelWithAsserts" else "RelWithDebInfo";
  # Installation is handled below, not by CMake's GNUInstallDirs/export rules.
  # Keep configure hooks and package isolation without passing unused install
  # directory or obsolete export-registry options from the generic CMake hook.
  configurePhase = ''
    runHook preConfigure
    mkdir -p build
    cd build
    flagsArray=()
    concatTo flagsArray cmakeFlags cmakeFlagsArray
    cmake "$cmakeDir" -GNinja \
      -DCMAKE_BUILD_TYPE="$cmakeBuildType" \
      -DCMAKE_INSTALL_PREFIX="$out" \
      -DCMAKE_INSTALL_NAME_DIR="$out/lib" \
      -DCMAKE_AR="$(command -v "$AR")" \
      -DCMAKE_RANLIB="$(command -v "$RANLIB")" \
      -DCMAKE_STRIP="$(command -v "$STRIP")" \
      -DCMAKE_FIND_USE_PACKAGE_REGISTRY=OFF \
      -DCMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY=OFF \
      "''${flagsArray[@]}"
    export CMAKE_BUILD_PARALLEL_LEVEL="$NIX_BUILD_CORES"
    runHook postConfigure
  '';
  cmakeFlags = [
    (lib.cmakeFeature "STAR_SOURCE_IDENTIFIER" sourceIdentifier)
    (lib.cmakeFeature "STAR_CXX_STANDARD" "26")
    (lib.cmakeFeature "FETCHCONTENT_SOURCE_DIR_STAR_LUA" "${luaSource}")
    (lib.cmakeBool "STAR_BUILD_GUI" guiSupport)
    # Maintenance utilities are not part of the installed distribution.
    (lib.cmakeBool "STAR_BUILD_DEV_TOOLS" false)
    (lib.cmakeBool "BUILD_TESTING" withTests)
    (lib.cmakeFeature "STAR_STD_MODULE_MANIFEST" "${stdenv.cc.bundledRuntime}/${stdenv.hostPlatform.config}/usr/lib/libc++.modules.json")
    (lib.cmakeFeature "CMAKE_C_COMPILER" "${stdenv.cc}/bin/clang")
    (lib.cmakeFeature "CMAKE_CXX_COMPILER" "${stdenv.cc}/bin/clang++")
    (lib.cmakeBool "STAR_ENABLE_STEAM_INTEGRATION" steamSupport)
    (lib.cmakeBool "STAR_ENABLE_DISCORD_INTEGRATION" discordSupport)
    # These binaries are copied from the build tree instead of CMake-installed.
    (lib.cmakeBool "CMAKE_SKIP_BUILD_RPATH" false)
    (lib.cmakeBool "CMAKE_BUILD_WITH_INSTALL_RPATH" true)
    (lib.cmakeBool "CMAKE_INSTALL_RPATH_USE_LINK_PATH" true)
    (lib.cmakeFeature "CMAKE_INSTALL_RPATH" (lib.makeLibraryPath runtimeLibraries))
    # Line tables retain file:line diagnostics without enormous test binaries.
    (lib.cmakeFeature "STAR_DEBUG_SYMBOL_LEVEL" (
      if sanitizers || threadSanitizer || copyProf || asserts then "minimal" else "default"
    ))
  ]
  ++ lib.optional (threadSanitizer || copyProf) (lib.cmakeBool "STAR_ENABLE_THINLTO" false)
  ++ lib.optional copyProf (lib.cmakeBool "STAR_COPYPROF" true)
  ++ lib.optional withBenchmarks (lib.cmakeBool "STAR_BUILD_BENCHMARKS" true)
  ++ lib.optional (withTests || withBenchmarks) (
    lib.cmakeFeature "STAR_DYNAMIC_LIB_FIXTURE_DIR" "${placeholder "out"}/libexec"
  )
  ++ lib.optionals steamSupport [
    (lib.cmakeFeature "STEAM_API_INCLUDE_DIR" "${sdks}/include")
    (lib.cmakeFeature "STEAM_API_LIBRARY" "${sdks}/lib/libsteam_api${sdkExtension}")
  ]
  ++ lib.optionals discordSupport [
    (lib.cmakeFeature "STAR_DISCORD_APPLICATION_ID" discordApplicationId)
    (lib.cmakeFeature "DISCORD_API_LIBRARY" "${sdks}/lib/libdiscord_game_sdk${sdkExtension}")
  ];

  # The NoAssets gate includes logic and loopback tests without a boot config.
  # game_tests needs a user's proprietary assets and writable storage, so it is
  # built and installed but never run here: the package ships
  # bin/run-game-tests (nix run .#game-tests) for that.
  #
  # ASan annotates mimalloc storage; debug checks validate pointers and padding.
  # LSan sees system allocations, not individual mimalloc private-heap blocks.
  doCheck = withTests;
  checkPhase = ''
    runHook preCheck
    ${
      if copyProf then
        ''
          export COPYPROF_OPTIONS="external_symbolizer_path=$XCLANG_ROOT/bin/llvm-symbolizer:must_allocate=true:obj_size_threshold=4095"
          ctest --no-tests=error -V -R '^copyprof_'
          # Check buffer ownership and cross-thread frees without inducing OOM
          # in the diagnostic runtime or collecting a full application profile.
          GTEST_FAIL_IF_NO_TEST_SELECTED=1 GTEST_FILTER='MemoryTest.*Transfer*:ByteArrayTest.*:LuaTest.GarbageCollection' \
            ctest --no-tests=error --output-on-failure -R '^core_tests$'
        ''
      else if threadSanitizer then
        ''
          export TSAN_OPTIONS="halt_on_error=1:external_symbolizer_path=$XCLANG_ROOT/bin/llvm-symbolizer"
          export GTEST_FAIL_IF_NO_TEST_SELECTED=1
          # TSan owns global new/delete, not Star's fail-fast OOM operators.
          GTEST_FILTER='WorldBudget.*:WorkerPoolTest.*:Thread.*:RpcPromiseTest.*:JsonRpcTest.*:Listener.*:Task.*:SimulationBatches.*:ExecutionScope.*:MemoryTest.*Transfer*:ObserverStreamTest.*' \
            ctest --no-tests=error -V -R '^core_tests$'
          ctest --no-tests=error -V -R '^(fixed_scheduler_tests|tcp_loopback_tests)$'
        ''
      else
        ''
          ${lib.optionalString sanitizers "ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 "}ctest --no-tests=error --output-on-failure -L '^NoAssets$'
        ''
    }
    runHook postCheck
  '';

  installPhase = ''
    runHook preInstall
    mkdir -p "$out/bin" "$out/libexec" "$out/share/asterbound/assets"
    install -Dm644 ../doc/OPENSOURCE.md "$out/share/doc/asterbound/OPENSOURCE.md"
    ${lib.optionalString copyProf ''
      ln -s "$XCLANG_ROOT/bin/llvm-symbolizer" "$out/bin/llvm-symbolizer"
    ''}

    for binary in ${lib.escapeShellArgs distBinaries}; do
      install -m755 "../dist/$binary" "$out/libexec/$binary"
    done
    for binary in ${lib.escapeShellArgs plain}; do
      ln -s "../libexec/$binary" "$out/bin/$binary"
    done
    ${lib.concatMapStrings (binary: ''
      install -m755 ${./launcher.sh} "$out/bin/${binary}"
      substituteInPlace "$out/bin/${binary}" \
        --replace-fail '@binary@' "$out/libexec/${binary}" \
        --replace-fail '@bundledAssets@' "$out/share/asterbound/assets"
    '') wrapped}
    ${lib.optionalString withTests ''
      # Runs game_tests against assets from the local filesystem; they cannot be
      # a build input because they are gitignored and not redistributable.
      install -m755 ${./run-game-tests.py} "$out/bin/run-game-tests"
      substituteInPlace "$out/bin/run-game-tests" \
        --replace-fail '@python@' '${python3}/bin/python3' \
        --replace-fail '@gameTests@' "$out/libexec/game_tests" \
        --replace-fail '@bundledAssets@' "$out/share/asterbound/assets"
    ''}
    cp -r ../assets/asterbound "$out/share/asterbound/assets/asterbound"
    cp -r ../assets/asterbound-compat "$out/share/asterbound/assets/asterbound-compat"
    cp -r ../assets/asterbound-legacy "$out/share/asterbound/assets/asterbound-legacy"
    install -m644 ../scripts/packing.config "$out/share/asterbound/packing.config"
    install -m644 ../scripts/ci/linux/sbinit.config \
      "$out/share/asterbound/sbinit.config.example"
    runHook postInstall
  '';

  passthru = {
    inherit
      imgui
      luaSource
      dependencies
      coreRuntimePath
      runtimeLibraries
      ;
    inherit
      guiSupport
      steamSupport
      discordSupport
      discordApplicationId
      withTests
      distBinaries
      ;
  };

  meta = {
    description = "Asterbound client and server, based on OpenStarbound";
    homepage = "https://github.com/ErodeesFleurs/Asterbound";
    platforms = [
      "x86_64-linux"
      "aarch64-linux"
    ];
    mainProgram = if guiSupport then "asterbound" else "asterbound_server";
    # Upstream carries no top-level license grant; do not invent one.
  };
}
