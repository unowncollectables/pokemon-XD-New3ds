#!/usr/bin/env python3
"""Writes a C file of trapping stubs for the symbols the census never reaches.

usage: stubs.py out.c obj1.o obj2.o ...
Every stub stops the program, so nothing can pass by silently falling into one.
"""
import subprocess, sys
out, objs = sys.argv[1], sys.argv[2:]
def names(flag):
    r = subprocess.run(["nm", flag, *objs], capture_output=True, text=True, check=True).stdout
    return {l.split()[-1] for l in r.splitlines() if l and not l.endswith(":")}
undef, defined = names("-u"), names("--defined-only")
libc = {"memcpy", "memset", "memmove", "malloc", "abort", "longjmp", "_setjmp", "__sigsetjmp", "signal", "setitimer", "siglongjmp", "setjmp", "memcmp", "bcmp", "__stack_chk_fail"}
data = {"hsdClass", "hsdObj"}
todo = sorted(n for n in undef - defined - libc if not n.startswith("_GLOBAL"))
with open(out, "w") as f:
    f.write("extern void abort(void); extern int puts(const char*);\n")
    for n in todo:
        if n in data:
            f.write(f"char {n}[4096];\n")
        else:
            f.write(f'void {n}(void) {{ puts("unexpected call: {n}"); abort(); }}\n')
print(len(todo), "stubs")
