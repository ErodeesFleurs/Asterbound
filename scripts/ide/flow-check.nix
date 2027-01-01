{ pkgs, check }:
let
  llvm = pkgs.llvmPackages_23;
  source = {
    expected = ./ExpectedAccess.cpp;
    reentrant = ./ReentrantBorrow.cpp;
    async = ./AsyncCapture.cpp;
    fast-math = ./FastMath.cpp;
    json-copy = ./JsonCopy.cpp;
    lua-stack = ./LuaStack.cpp;
  }.${check};
in
pkgs.runCommand "asterbound-${check}-check" { nativeBuildInputs = [ pkgs.stdenv.cc ]; } ''
  mkdir -p "$out/lib"
  g++ -std=c++20 -O1 -fPIC -shared -fno-rtti -fno-exceptions \
    -I${llvm.libclang.dev}/include -I${llvm.llvm.dev}/include \
    ${source} -o "$out/lib/flow-check.so"
''
