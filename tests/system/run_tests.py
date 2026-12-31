#!/usr/bin/env python3
"""Run the system layer's tests.

    run_tests.py --program FILE   every test of a program that is already built
    run_tests.py --others DIR     build and run the other kinds, in DIR:
        optimised   64-bit, without the checkers the main build has
        32-bit      as on the 3DS, optimised, without a C library
        ARM11       machine code for the 3DS's processor; nothing is run

Each test is a process of its own. --others needs gcc or clang on 64-bit x86
Linux, and clang for ARM11. The files for the 3DS itself (os/ctr) join in there
when LIBCTRU names libctru's include folder.
"""
import os, shutil, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
LAYER = os.path.normpath(os.path.join(HERE, "..", "..", "platform", "n3ds"))
PARTS = ["os", "vi", "pad", "si", "dvd", "ar", "card", "hooks"]
RUNTIME = ["compat/xd_runtime.c", "compat/xd_missing.c"]
# What libctru expects of its C library.
LOCK_H = """#include <stdint.h>
typedef int32_t _LOCK_T;
typedef struct { int32_t lock; uint32_t thread_tag; uint32_t counter; } _LOCK_RECURSIVE_T;
"""
WARN = ["-std=gnu11", "-Wall", "-Wextra", "-Werror"]


def layer():
    out = []
    for p in PARTS:
        d = os.path.join(LAYER, p)
        if os.path.isdir(d):
            out += sorted(os.path.join(d, f) for f in os.listdir(d) if f.endswith((".c", ".S")))
    return out + [os.path.join(LAYER, f) for f in RUNTIME]


def tests(host):
    names = sorted(f for f in os.listdir(HERE) if f.startswith("test_") and f.endswith(".c"))
    return [os.path.join(HERE, f) for f in names + ["fake_disc.c", "stand_ins.c"] + host]


def run(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, **kw)


def build(name, cc, flags, sources, out):
    os.makedirs(out, exist_ok=True)
    def one(src):
        obj = os.path.join(out, os.path.basename(src) + ".o")
        inc = ["-I" + os.path.join(LAYER, "include"), "-I" + HERE]
        r = run([cc, *WARN, *flags, *inc, "-c", src, "-o", obj])
        if r.returncode:
            print(r.stderr[:3000])
        return obj if r.returncode == 0 else None
    with ThreadPoolExecutor() as ex:
        objs = list(ex.map(one, sources))
    if None in objs:
        print(f"{name}: does not compile")
        return None
    exe = os.path.join(out, "tests")
    r = run([cc, *flags, *objs, "-o", exe])
    if r.returncode:
        print(r.stderr[:3000])
        print(f"{name}: does not link")
        return None
    return exe


def run_all(name, exe):
    env = dict(os.environ, ASAN_OPTIONS="handle_segv=1:detect_leaks=0:detect_stack_use_after_return=0",
               UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1")
    before = os.environ.get("XD_RUN", "").split()  # tests/arm/run_tests.py: qemu-arm
    names = run([*before, exe]).stdout.split()
    if not names:
        print(f"{name}: lists no tests")
        return 1
    def one(t):
        try:
            return t, run([*before, exe, t], env=env, timeout=60 if before else 20)
        except subprocess.TimeoutExpired:
            return t, None
    bad, checks = 0, 0
    with ThreadPoolExecutor() as ex:
        for t, r in ex.map(one, names):
            if r is None or r.returncode:
                bad += 1
                print(f"  {name}: {t}: " + ("did not end" if r is None else f"code {r.returncode} " + (r.stdout + r.stderr)[-1500:]))
            elif " checks" in r.stdout:
                checks += int(r.stdout.split("ok ")[-1].split()[0])
    print(f"{name}: {len(names) - bad} of {len(names)} tests passed, {checks} checks")
    return bad


def main():
    if len(sys.argv) != 3 or sys.argv[1] not in ("--program", "--others"):
        sys.exit(__doc__)
    if sys.argv[1] == "--program":
        return 1 if run_all(os.path.basename(sys.argv[2]), sys.argv[2]) else 0
    work = sys.argv[2]
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    cc = shutil.which("gcc") or shutil.which("clang")
    virtual = layer() + tests(["host_virtual.c"])
    bare = ["-m32", "-O2", "-DBARE32", "-ffreestanding", "-fno-pic", "-no-pie", "-fno-stack-protector",
            "-U_FORTIFY_SOURCE", "-fno-tree-loop-distribute-patterns", "-nostdlib", "-static", *bare_headers(work)]
    bad = 0
    for name, flags, sources in (("optimised", ["-O2"], virtual),
                                 ("32-bit", bare, virtual + [os.path.join(HERE, "bare32.c")])):
        exe = build(name, cc, flags, sources, os.path.join(work, name))
        bad += 1 if exe is None else run_all(name, exe)
    if shutil.which("clang"):
        bad += arm_compile(work)
    else:
        print("ARM11: NOT RUN, it needs clang")
    return 1 if bad else 0


def arm_compile(tmp):
    """Machine code for the 3DS's processor, with 32-bit types named as in
    devkitARM, where uint32_t is an unsigned long. PC headers stand in for its C
    library, so this says nothing about linking."""
    shim = tempfile.mkdtemp(dir=tmp)
    for d in ("bits", "sys"):
        os.makedirs(os.path.join(shim, d))
    types = open("/usr/include/x86_64-linux-gnu/bits/types.h").read()
    for a, b in (("signed int __int32_t", "long __int32_t"), ("unsigned int __uint32_t", "unsigned long __uint32_t")):
        types = types.replace("typedef " + a, "typedef " + b)
    open(os.path.join(shim, "bits", "types.h"), "w").write(types)
    open(os.path.join(shim, "sys", "lock.h"), "w").write(LOCK_H)
    ctru, ctr = os.environ.get("LIBCTRU"), os.path.join(LAYER, "os", "ctr")
    sources = layer() + ([os.path.join(ctr, f) for f in sorted(os.listdir(ctr)) if f.endswith(".c")] if ctru else [])
    res = subprocess.check_output(["clang", "-print-resource-dir"], text=True).strip()
    flags = ["--target=arm-none-eabi", "-mcpu=mpcore", "-mfpu=vfpv2", "-mfloat-abi=hard", "-ffreestanding", "-O2",
             "-std=gnu11", "-Wall", "-Wextra", "-Wno-format", "-Wno-builtin-macro-redefined", "-U__UINT32_TYPE__",
             "-U__INT32_TYPE__", "-D__UINT32_TYPE__=long unsigned int", "-D__INT32_TYPE__=long int", "-nostdinc",
             "-isystem", res + "/include", "-isystem", shim, *bare_headers(tmp), "-isystem", "/usr/include", "-I" + os.path.join(LAYER, "include"),
             *(["-isystem", ctru, "-D__3DS__"] if ctru else [])]

    def one(src):
        r = subprocess.run(["clang", *flags, "-c", src, "-o", os.path.join(tmp, "arm_" + os.path.basename(src) + ".o")],
                           capture_output=True, text=True)
        return src, r
    with ThreadPoolExecutor() as ex:
        done = list(ex.map(one, sources))
    bad = [(s, r) for s, r in done if r.returncode or "warning:" in r.stderr]
    for s, r in bad:
        print("  ARM11: " + os.path.relpath(s, LAYER) + "\n" + r.stderr[:1500])
    print(f"ARM11: {len(done) - len(bad)} of {len(done)} files compile" + ("" if ctru else " (os/ctr left out: LIBCTRU is not set)"))
    return len(bad)


def bare_headers(work):
    """The 64-bit headers need one file that only a 32-bit C library brings."""
    d = os.path.join(work, "headers32")
    os.makedirs(os.path.join(d, "gnu"), exist_ok=True)
    open(os.path.join(d, "gnu", "stubs-32.h"), "w").close()
    return ["-isystem", d, "-isystem", "/usr/include/x86_64-linux-gnu"]


if __name__ == "__main__":
    sys.exit(main())
