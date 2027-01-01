#!/usr/bin/env python3
"""Exercise the local cache with real Clang modules in the lint shell."""

import json
import os
import shlex
import shutil
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory
from time import monotonic

ROOT = Path(__file__).resolve().parents[2]


def exercise(root):
    ide = root / "scripts/ide"
    ide.mkdir(parents=True)
    for name in (
        "check-borrows.py",
        "analyzer_cache.py",
        "lint_scope.py",
        "project-checks.json",
        "ExpectedAccess.cpp",
        "ReentrantBorrow.cpp",
        "AsyncCapture.cpp",
        "FastMath.cpp",
        "JsonCopy.cpp",
        "LuaStack.cpp",
        "WireNarrowing.cpp",
        "flow-check.nix",
    ):
        shutil.copy(ROOT / "scripts/ide" / name, ide)
    shutil.copy(ROOT / ".clang-tidy", root)
    build = root / "build/clangd"
    build.mkdir(parents=True)
    db = build / "compile_commands.json"
    entries = []

    def unit(name, text):
        path = root / "source" / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
        output = f"{path.parent.name}/CMakeFiles/example.dir/{path.name}.o"
        command = shlex.join(
            [shutil.which("clang++"), "-std=c++23", "-o", output, "-c", str(path)]
        )
        entries.append(
            {
                "command": command,
                "file": str(path),
                "directory": str(build),
                "output": output,
            }
        )
        return path

    base = unit("core/base.cppm", "export module base;\nexport constexpr int N = 2;\n")
    unit(
        "game/wrapper.cppm",
        "export module wrapper;\nimport base;\nexport constexpr int D = N;\n",
    )
    unit("test/use.cpp", "import wrapper;\nint divide(int x) { return x / D; }\n")
    leaf = unit("benchmark/other.cpp", "int other() { return 1; }\n")
    db.write_text(json.dumps(entries))

    def run(label, hits=None, failure=False):
        args = [sys.executable, "-B", str(ide / "check-borrows.py"), "--gate"]
        if hits is not None:
            args.append("--cache")
        start = monotonic()
        result = subprocess.run(
            args, check=False, cwd=root, text=True, capture_output=True
        )
        print(f"{label}: {monotonic() - start:.2f}s", flush=True)
        report = root / "build/analyzer-gate.json"
        if failure:
            if (
                not result.returncode
                or report.exists()
                or "clang-analyzer-core.DivideZero" not in result.stderr
            ):
                raise RuntimeError(result.stdout + result.stderr)
            return
        if result.returncode or (
            hits is not None and f"{hits} hits, {4 - hits} misses" not in result.stdout
        ):
            raise RuntimeError(result.stdout + result.stderr)
        return json.loads(report.read_text())

    clean = run("uncached")
    if len(clean["units"]) != 4 or clean["findings"]:
        raise RuntimeError(clean)
    for label, hits in [("cold", 0), ("warm", 4)]:
        if run(label, hits) != clean:
            raise RuntimeError("Cached and uncached inventories differ")
    leaf.write_text("int other() { return 2; }\n")
    run("leaf", 3)
    entries[-1]["command"] = entries[-1]["command"].replace(" -o ", " -DLOCAL=1 -o ")
    db.write_text(json.dumps(entries))
    run("flags", 3)
    for pcm in (root / "build/analysis-cache/analyzer-gate").glob("*.pcm"):
        pcm.write_bytes(b"corrupt")
    run("damaged PCMs", 1)
    (root / "source/core/options.h").write_text("#define SCALE 3\n")
    run("header change", 0)
    old = base.stat()
    base.write_text(base.read_text().replace("N = 2", "N = 0"))
    os.utime(base, ns=(old.st_atime_ns, old.st_mtime_ns))
    run("transitive failure", 0, failure=True)
    run("failed results not reused", 0, failure=True)
    base.write_text(base.read_text().replace("N = 0", "N = 3"))
    run("repair", 1)

    # Imported declarations, both operand orders, and a lookalike method.
    base.write_text(
        "export module base;\nexport constexpr int N = 3;\n"
        "export namespace Star { struct String { unsigned utf8_size() const; }; }\n"
    )
    leaf.write_text(
        "import base;\nstruct Other { unsigned utf8_size() const; };\n"
        "bool a(Star::String s) { return s.utf8_size() == 0; }\n"
        "bool b(Star::String s) { return 0 == s.utf8_size(); }\n"
        "bool c(Other s) { return s.utf8_size() == 0; }\n"
        "bool d(Star::String s) { return s.utf8_size() == 1; }\n"
    )
    args = [sys.executable, "-B", str(ide / "check-borrows.py"), "--project", "--cache"]
    report = root / "build/project-checks.json"
    for _ in range(2):
        subprocess.run(args, cwd=root, check=True)
        rows = json.loads(report.read_text())["findings"]
        if [(r["check"], r["line"]) for r in rows] != [
            ("custom-asterbound-string-empty", 3),
            ("custom-asterbound-string-empty", 4),
        ]:
            raise RuntimeError(rows)
    registry = ide / "project-checks.json"
    rules = json.loads(registry.read_text())
    rules[0]["Query"] = "match unknownMatcher()"
    registry.write_text(json.dumps(rules))
    bad = subprocess.run(args, check=False, cwd=root, capture_output=True, text=True)
    if not bad.returncode or report.exists() or "unknownMatcher" not in bad.stderr:
        raise RuntimeError(
            "Invalid query did not invalidate the cache and fail analysis"
        )

    # Exercise the actual libc++ specialization, including a loop back-edge.
    headers = (
        (Path(os.environ["NIX_CC"]) / "nix-support/libcxx-cxxflags").read_text().strip()
    )
    entries[-1]["command"] = entries[-1]["command"].replace(" -o ", f" {headers} -o ")
    db.write_text(json.dumps(entries))
    leaf.write_text("""#include <expected>
struct Item { int x; };
using R = std::expected<Item, int>;
R get();
void change(R&);
int bad(R r) { return r->x; }
int deref(R r) { return (*r).x; }
int wrong(R r) { if (r) return r.error(); return 0; }
int raw() { return get().value().x; }
int ok(R r) { if (!r) return r.error(); return r->x; }
int branch(R r) { return r.has_value() ? (*r).x : r.error(); }
bool both(R r) { return r && r.value().x; }
int changed(R r) { if (!r) return 0; change(r); return r->x; }
int loop(R r, bool b) { if (!r) return 0; while (b) { int i = r->x; r = get(); } return 0; }
int init() { R r = Item{}; return r->x; }
int failed() { R r = std::unexpected(1); return r.error(); }
int moved(R r) { if (r) return 0; return std::move(r.error()); }
""")
    for _ in range(2):
        subprocess.run([*args[:-2], "--expected", "--cache"], cwd=root, check=True)
        rows = json.loads((root / "build/expected.json").read_text())["findings"]
        if sorted(r["line"] for r in rows) != [6, 7, 8, 9, 13, 14]:
            raise RuntimeError(rows)

    leaf.write_text("""#include <expected>
#include <functional>
#include <memory>
#include <map>
#include <vector>
using M = std::map<int, int>;
using F = std::function<void()>;
using V = std::vector<int>;
using H = std::expected<std::reference_wrapper<int>, int>;
H lookup();
int indirect(V& v, void (*cb)()) { int& x = v[0]; cb(); return x; }
int iter(M& m, F cb) { auto it = m.find(0); cb(); return it->second; }
int fresh(M& m, F cb) { auto it = m.find(0); cb(); it = m.find(0); return it->second; }
int view(F cb) { auto h = lookup(); std::invoke(cb); return h->get(); }
int copy(V& v, F cb) { int x = v.front(); cb(); return x; }
int branch(V& v, F cb, bool b) { int& x = v.at(0); if (b) cb(); return x; }
int split(V& v, F cb, bool b) { int& x = v.at(0); if (b) { cb(); return 0; } return x; }
int pin(std::vector<std::shared_ptr<int>>& v, F cb) { auto p = v[0]; cb(); return *p; }
int before(V& v, F cb) { int& x = v.at(0); int y = x; cb(); return y; }
int loop(V& v, F cb, int n) { int* p = v.data(); while (n--) { *p += 1; cb(); } return 0; }
int renew(V& v, F cb) { auto p = v.data(); cb(); p = v.data(); return *p; }
struct Lua { void invoke(); };
int script(V& v, Lua& lua) {
    auto& x = v.front();
    lua.invoke();
    return x;
}
int local(V& v) { auto f = [] { return 1; }; auto& x = v.front(); f(); return x; }
int forwarded(V& v, F cb) { auto f = [&] { cb(); }; auto& x = v.front(); f(); return x; }
""")
    for _ in range(2):
        subprocess.run([*args[:-2], "--reentrant", "--cache"], cwd=root, check=True)
        rows = json.loads((root / "build/reentrant.json").read_text())["findings"]
        if sorted(r["line"] for r in rows) != [11, 12, 14, 16, 20, 26, 29]:
            raise RuntimeError(rows)
        script = next(r for r in rows if r["line"] == 26)
        if [note["line"] for note in script["notes"]] != [24, 25]:
            raise RuntimeError(script)

    leaf.write_text("""#include <functional>
#include <thread>
#include <memory>
#include <future>
#include <string_view>
auto escape(int x) { return [&] { return x; }; }
auto owned(int x) { return [x] { return x; }; }
void joined(int x) { std::thread t([&x] { ++x; }); t.join(); }
void detached(int x) { std::thread t([&] { ++x; }); t.detach(); }
void scoped(int x) { std::jthread t([&] { ++x; }); }
void branch(int x, bool b) { std::thread t([&] { ++x; }); if (b) t.join(); else t.detach(); }
auto delayed(int x) { return std::async(std::launch::async, [&] { return x; }); }
int done(int x) { auto f = std::async([&] { return x; }); return f.get(); }
auto pointer(int x) { return [p = &x] { return *p; }; }
auto ref(int x) { return [r = std::ref(x)] { return r.get(); }; }
auto view(std::string_view s) { return [s] { return s.size(); }; }
auto shared(std::shared_ptr<int> p) { return [p] { return *p; }; }
struct A {
    int n;
    auto self() { return [this] { return n; }; }
    auto snapshot() { return [*this] { return n; }; }
};
int inline_call(int x) { return [&] { return x; }(); }
auto named(int x) { auto task = [&x] { return x; }; return task; }
auto returned(int x) { auto f = std::async([&] { return x; }); return f; }
void local() { int n = 1; std::jthread t([&] { ++n; }); }
auto local_ref() { int n = 1; return [&n] { return n; }; }
""")
    for _ in range(2):
        subprocess.run([*args[:-2], "--async-capture", "--cache"], cwd=root, check=True)
        rows = json.loads((root / "build/async.json").read_text())["findings"]
        if sorted(r["line"] for r in rows) != [
            6,
            9,
            11,
            12,
            14,
            15,
            16,
            20,
            24,
            25,
            27,
        ]:
            raise RuntimeError(rows)
        if not all(
            r["notes"] and r["check"] == "asterbound-async-capture" for r in rows
        ):
            raise RuntimeError(rows)

    leaf.write_text("""#include <cmath>
#include <limits>
bool finite_test(float x) { return std::isfinite(x); }
bool nan_test(float x) { return std::isnan(x); }
bool inf_test(float x) { return std::isinf(x); }
bool self(float x) { return x != x; }
bool bound(float x) { return x == std::numeric_limits<float>::infinity(); }
bool builtin(double x) { return __builtin_isfinite(x); }
int category(double x) { return std::fpclassify(x); }
bool integral(int x) { return std::isfinite(x); }
namespace local { bool isnan(float); }
bool unrelated(float x) { return local::isnan(x); }
bool side(volatile float& x) { return x == x; }
template<class T> bool generic(T x) { return std::isfinite(x); }
bool protected_test(float x) {
#pragma float_control(precise, on)
    return std::isfinite(x);
}
""")
    original = entries.pop()
    both = [3, 8, 9, 14]
    nan = [4, 6]
    inf = [5, 7]
    variants = {
        "strict": ("-ffp-contract=fast", []),
        "nan": ("-fno-honor-nans", both + nan),
        "inf": ("-fno-honor-infinities", both + inf),
        "fast": ("-ffast-math", both + nan + inf),
        "image": (
            "-fno-honor-nans -fno-honor-infinities -fhonor-infinities -fhonor-nans",
            [],
        ),
    }
    for target, (flags, _) in variants.items():
        output = original["output"].replace("example.dir", target + ".dir")
        command = (
            original["command"]
            .replace(original["output"], output)
            .replace(" -o ", f" {flags} -o ")
        )
        entries.append(dict(original, command=command, output=output))
    db.write_text(json.dumps(entries))
    for _ in range(2):
        subprocess.run([*args[:-2], "--fast-math", "--cache"], cwd=root, check=True)
        rows = json.loads((root / "build/fast-math.json").read_text())["findings"]
        actual = sorted((r["target"], r["line"]) for r in rows)
        wanted = sorted(
            (target + ".dir", line)
            for target, (_, lines) in variants.items()
            for line in lines
        )
        if actual != wanted:
            raise RuntimeError((actual, wanted))

    lua = Path(os.environ["FETCHCONTENT_SOURCE_DIR_STAR_LUA"])
    leaf.write_text("""extern "C" {
#include "lua.h"
}
void early(lua_State* L, bool exit) { lua_pushnil(L); if (exit) return; lua_pop(L, 1); }
void balanced(lua_State* L, bool b) { int top=lua_gettop(L); if(b) lua_pushnil(L); lua_settop(L,top); }
int callback(lua_State* L) { if(lua_gettop(L)) return 0; lua_pushnil(L); return 1; }
char lost(lua_State* L) { auto s=lua_tostring(L,-1); lua_pop(L,1); return *s; }
char rooted(lua_State* L) { auto s=lua_tostring(L,-1); lua_pushnil(L); lua_pop(L,1); return *s; }
char closed(lua_State* L) { auto s=lua_tostring(L,-1); lua_close(L); return *s; }
char other(lua_State* L, lua_State* R) { auto s=lua_tostring(L,-1); lua_pop(R,1); return *s; }
void thrown(lua_State* L, bool b) { lua_pushnil(L); if(b) throw 1; lua_pop(L,1); }
""")
    command = original["command"].replace(" -o ", f" -I{lua} -o ")
    db.write_text(
        json.dumps([*entries[: -len(variants)], dict(original, command=command)])
    )
    for _ in range(2):
        subprocess.run([*args[:-2], "--lua-stack", "--cache"], cwd=root, check=True)
        rows = json.loads((root / "build/lua-stack.json").read_text())["findings"]
        if sorted(r["line"] for r in rows) != [4, 7, 9, 11] or not all(
            r["notes"] for r in rows
        ):
            raise RuntimeError(rows)

    leaf.write_text("""#include <memory_resource>
#include <thread>
#include <future>
#include <vector>
using namespace std::pmr;
void shared() { unsynchronized_pool_resource r; std::thread t([&r]{ r.release(); }); t.join(); }
void safe() { synchronized_pool_resource r; std::thread t([&r]{ r.release(); }); t.join(); }
void moved() { monotonic_buffer_resource r; vector<int> v(&r); std::jthread t([x=std::move(v)]{ return x.size(); }); }
void copied() { monotonic_buffer_resource r; vector<int> v(&r); std::jthread t([v]{ return v.size(); }); }
void wrong() { unsynchronized_pool_resource a,b; auto p=a.allocate(8); b.deallocate(p,8); }
void right() { unsynchronized_pool_resource a; auto p=a.allocate(8); a.deallocate(p,8); }
auto delayed() { monotonic_buffer_resource r; polymorphic_allocator<int> a(&r); return std::async([a]{ return a.resource(); }); }
void local() { std::thread t([]{ unsynchronized_pool_resource r; r.release(); }); t.join(); }
void tls() { thread_local unsynchronized_pool_resource r; std::jthread t([p=&r]{ p->release(); }); }
void own() { thread_local unsynchronized_pool_resource r; std::jthread t([]{ r.release(); }); }
auto escape(int x) { return [&x]{ return x; }; }
""")
    for _ in range(2):
        subprocess.run([*args[:-2], "--allocator", "--cache"], cwd=root, check=True)
        rows = json.loads((root / "build/allocator.json").read_text())["findings"]
        if sorted(r["line"] for r in rows) != [6, 8, 10, 12, 14] or not all(
            r["notes"] for r in rows
        ):
            raise RuntimeError(rows)

    for _ in range(2):
        subprocess.run([*args[:-2], "--flows", "--cache"], cwd=root, check=True)
        combined = json.loads((root / "build/flows.json").read_text())
        allocator = [
            r
            for r in combined["findings"]
            if r["check"] == "asterbound-allocator-family-escape"
        ]
        if allocator != rows or not any(
            r["check"] == "asterbound-async-capture" for r in combined["findings"]
        ):
            raise RuntimeError(combined)


if __name__ == "__main__":
    with TemporaryDirectory() as temporary:
        exercise(Path(temporary))
