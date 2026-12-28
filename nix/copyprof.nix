{
  lib,
  stdenv,
  fetchurl,
  cmake,
  ninja,
  python3,
  zlib,
}:
let
  revision = "b4c67281fdd8ab60aad4ed19894e3ed5b6ae0c68";
  triple = stdenv.hostPlatform.config;
in
# Build the driver, module scanner and profiler from one immutable snapshot.
# Keep the project's pinned libc++ headers, std module sources and ABI libraries.
stdenv.mkDerivation {
  pname = "clang-copyprof";
  version = "24.0.0-unstable-2026-12-27";
  src = fetchurl {
    name = "llvm-project-${revision}.tar.gz";
    url = "https://codeload.github.com/llvm/llvm-project/tar.gz/${revision}";
    hash = "sha256-P52UeDc+Dajk8N/hlR7hvEmZhU1uoD9I2/kFfrgKM4k=";
  };
  nativeBuildInputs = [
    cmake
    ninja
    python3
  ];
  # RelWithDebInfo uses -gz=zlib, including for module providers.
  buildInputs = [ zlib ];
  cmakeDir = "../llvm";
  cmakeBuildType = "Release";
  cmakeFlags = [
    "-GNinja"
    "-DLLVM_ENABLE_PROJECTS=clang;compiler-rt"
    "-DLLVM_TARGETS_TO_BUILD=X86"
    "-DLLVM_DEFAULT_TARGET_TRIPLE=${triple}"
    "-DLLVM_ENABLE_PER_TARGET_RUNTIME_DIR=ON"
    "-DCLANG_VC_REPOSITORY=https://github.com/llvm/llvm-project"
    "-DCLANG_VC_REVISION=${revision}"
    "-DLLVM_INCLUDE_TESTS=OFF"
    "-DLLVM_INCLUDE_BENCHMARKS=OFF"
    "-DLLVM_ENABLE_ZLIB=FORCE_ON"
    # LLVM runs TableGen before Nix fixes up installed binaries' RPATHs.
    "-DZLIB_LIBRARY=${zlib.static}/lib/libz.a"
    "-DLLVM_ENABLE_ZSTD=OFF"
    "-DLLVM_ENABLE_LIBXML2=OFF"
    "-DLLVM_PARALLEL_LINK_JOBS=1"
    "-DCOMPILER_RT_BUILD_COPYPROF=ON"
  ];
  buildPhase = ''
    runHook preBuild
    ninja -j "$NIX_BUILD_CORES" copyprof
    ninja -j "$NIX_BUILD_CORES" clang clang-scan-deps clang-resource-headers
    runHook postBuild
  '';
  installPhase = ''
    runHook preInstall
    install -Dt "$out/bin" bin/clang bin/clang-scan-deps
    ln -s clang "$out/bin/clang++"
    mkdir -p "$out/lib/clang"
    cp -r lib/clang/24 "$out/lib/clang/"
    runtime="$out/lib/clang/24/lib/${triple}"
    test -s "$runtime/libclang_rt.copyprof.a"
    test -s "$runtime/libclang_rt.copyprof_cxx.a"
    sdk=${stdenv.cc.bundledRuntime}
    ln -s "$sdk/lib/clang/23/lib/${triple}/"{clang_rt.crt*.o,libclang_rt.builtins.a} "$runtime/"
    ln -s "$sdk/"{libc++,${triple}} "$out/"
    ln -s "$sdk/bin/"{xclang,ld.lld,llvm-symbolizer} "$out/bin/"
    install -Dm644 ../llvm/LICENSE.TXT "$out/share/doc/llvm/LICENSE.TXT"
    runHook postInstall
  '';
  meta = {
    description = "Clang and compiler-rt for Asterbound copy profiling";
    license = lib.licenses.asl20;
    platforms = [ "x86_64-linux" ];
  };
}
