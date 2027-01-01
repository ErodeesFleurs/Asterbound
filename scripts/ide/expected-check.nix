{ pkgs }:
let
  llvm = pkgs.llvmPackages_23;
in
pkgs.runCommand "asterbound-expected-check" { nativeBuildInputs = [ pkgs.stdenv.cc ]; } ''
  mkdir -p "$out/lib"
  g++ -std=c++20 -O1 -fPIC -shared -fno-rtti -fno-exceptions \
    -I${llvm.libclang.dev}/include -I${llvm.llvm.dev}/include \
    ${./ExpectedAccess.cpp} -o "$out/lib/expected-check.so"
''
