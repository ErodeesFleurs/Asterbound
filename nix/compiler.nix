{
  lib,
  stdenvNoCC,
  xclang,
  bintools,
  wrapCCWith,
  sanitizers ? false,
  sanitizerRuntime ? null,
}:
let
  triple = stdenvNoCC.hostPlatform.config;
  toolchain = xclang // {
    isClang = true;
    langC = true;
    langCC = true;
  };
  sanitizerInclude =
    if sanitizerRuntime != null then
      "${sanitizerRuntime}/include"
    else
      "${toolchain}/${triple}/usr/lib/asan/include";
  sanitizerLibraryDir =
    if sanitizerRuntime != null then
      "${sanitizerRuntime}/lib"
    else
      "${toolchain}/${triple}/usr/lib/asan";
in
(wrapCCWith {
  cc = toolchain;
  inherit bintools;
  useCcForLibs = false;
  gccForLibs = null;
  libcxx = toolchain;
  # Keep Nix's glibc, but use the archive's headers and hermetic static
  # libc++/libc++abi/libunwind. C++ dependencies must also be linked statically.
  extraBuildCommands = ''
    # CMake 4.5 uses --precompile without -c for standalone module BMIs.
    # The pinned cc-wrapper would otherwise inject linker flags into Clang.
    substituteInPlace "$out/bin/clang++" \
      --replace-fail '-[cSEM] | -MM)' '-[cSEM] | -MM | --precompile)'
    # The official Linux driver runs on musl; target Nix glibc explicitly.
    echo '--no-default-config --target=${triple} -resource-dir=${toolchain}/lib/clang/${lib.versions.major toolchain.version}' >> "$out/nix-support/cc-cflags"
    # cc-wrapper also supplies C++ defaults when clang is used as a C driver.
    # Driver configuration keeps these includes C++-only, as in xclang's own
    # target configs, without unused C++ command-line arguments in C probes.
    cat > "$out/nix-support/libcxx-headers.cfg" <<'EOF'
    ${lib.optionalString sanitizers "-stdlib++-isystem ${sanitizerInclude}"}
    -stdlib++-isystem ${toolchain}/libc++/include/${triple}/c++/v1
    -stdlib++-isystem ${toolchain}/libc++/include/c++/v1
    EOF
    echo "--config=$out/nix-support/libcxx-headers.cfg" >> "$out/nix-support/libcxx-cxxflags"
    echo '-stdlib=libc++ ${
      if sanitizers then "-nostdlib++ ${sanitizerLibraryDir}/libc++.a" else "-static-libstdc++"
    }' >> "$out/nix-support/libcxx-ldflags"
    ${lib.optionalString (sanitizers && sanitizerRuntime != null) ''
      echo '-L${sanitizerLibraryDir}' >> "$out/nix-support/cc-ldflags"
    ''}
    echo '-L${toolchain}/${triple}/usr/lib' >> "$out/nix-support/cc-ldflags"
    cat > "$out/nix-support/cc-wrapper-hook" <<'EOF'
    if [[ "$dontLink" != 1 ]]; then
      extraAfter+=(-rtlib=compiler-rt -unwindlib=libunwind -static-libgcc -fuse-ld=lld)
    fi
    EOF
    # clang-scan-deps parses the command after "--" itself, without executing
    # the CC wrapper. Give that command the same toolchain/header flags.
    cat > "$out/bin/clang-scan-deps" <<'EOF'
    #!${stdenvNoCC.shell}
    set -euf
    scan_args=()
    while (( $# )) && [[ "$1" != "--" ]]; do
      scan_args+=("$1")
      shift
    done
    if (( $# == 0 )); then
      exec ${toolchain}/bin/clang-scan-deps "''${scan_args[@]}"
    fi
    shift
    compiler="$1"
    shift
    # Reuse Nix's flag and hardening loaders, including their before/after
    # ordering. PCH scanning must agree with compilation about PIC and PIE.
    source @wrapper@/nix-support/utils.bash
    path_backup="$PATH"
    cInclude=1
    source ${bintools}/nix-support/add-flags.sh
    source @wrapper@/nix-support/add-flags.sh
    source @wrapper@/nix-support/add-hardening.sh
    suffix=${lib.replaceStrings [ "-" "." ] [ "_" "_" ] stdenvNoCC.hostPlatform.config}
    compile_flags="NIX_CFLAGS_COMPILE_$suffix"
    before_flags="NIX_CFLAGS_COMPILE_BEFORE_$suffix"
    stdlib_flags="NIX_CXXSTDLIB_COMPILE_$suffix"
    extraBefore=("''${hardeningCFlagsBefore[@]}" ''${!before_flags})
    extraAfter=("''${hardeningCFlagsAfter[@]}" ''${!compile_flags} ''${!stdlib_flags})
    params=("$@")
    source @wrapper@/nix-support/add-local-cc-cflags-before.sh
    exec ${toolchain}/bin/clang-scan-deps "''${scan_args[@]}" -- "$compiler" \
      "''${extraBefore[@]}" "$@" "''${extraAfter[@]}"
    EOF
    substituteInPlace "$out/bin/clang-scan-deps" --replace-fail '@wrapper@' "$out"
    chmod +x "$out/bin/clang-scan-deps"
  '';
}).overrideAttrs
  (old: {
    passthru = (old.passthru or { }) // {
      bundledRuntime = toolchain;
      xclangVersion = xclang.version;
      inherit sanitizers;
      inherit sanitizerRuntime;
    };
  })
