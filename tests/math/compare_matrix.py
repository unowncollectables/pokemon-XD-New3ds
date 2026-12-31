#!/usr/bin/env python3
"""Hold compat/xd_matrix.c against the console library's own C versions.

    compare_matrix.py DECOMP BUILD_FOLDER

DECOMP is a checkout of Pokemon-XD-Decomp outside this repository. Its src/dolphin/mtx has most of
these functions in C as well; they are taken out into the build folder under other names, compiled
there, and called with the same made-up numbers as ours.
"""
import os, re, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
OURS = os.path.join(HERE, "..", "..", "platform", "n3ds", "compat", "xd_matrix.c")
decomp, out = sys.argv[1:]
os.makedirs(out, exist_ok=True)

# How to call each: m a matrix, v a vector, q a quaternion, f a number, p a turn's quaternion, s from 0 to 1;
# in front, what comes back: M a matrix, 4 one of 4 by 4, V, Q, f, or r, a matrix if there is one.
CALLS = """
MTXIdentity M | MTXCopy m M | MTXConcat m m M | MTXTranspose m M | MTXInverse m r | MTXInvXpose m r | MTXTrans M f f f
MTXScale M f f f | MTXTransApply m M f f f | MTXScaleApply m M f f f | MTXRotAxisRad M v f | MTXQuat M q | MTXMultVec m v V
MTXMultVecSR m v V | MTXLookAt M v v v | MTXFrustum 4 a a a a a a | MTXPerspective 4 b a a a | MTXOrtho 4 a a a a a a
MTXLightFrustum M a a a a a f f f f | MTXLightPerspective M b a f f f f | MTXLightOrtho M a a a a f f f f
VECAdd v v V | VECSubtract v v V | VECScale v V f | VECCrossProduct v v V | VECNormalize v V
QUATMultiply q q Q | QUATInverse q Q | QUATRotAxisRad Q v f | QUATMtx Q t | QUATLerp q q Q s | QUATSlerp p p Q s
""".replace("\n", "|").split("|")
NUMBERS = "VECMag v | VECSquareMag v | VECDotProduct v v | VECDistance v v | VECSquareDistance v v".split("|")

found = {}
for name in ("mtx.c", "mtx44.c", "mtxvec.c", "vec.c", "quat.c"):
    text = open(os.path.join(decomp, "src/dolphin/mtx", name), encoding="latin-1").read()
    for m in re.finditer(r"^(void|u32|f32) C_(\w+)\(([^;{}]*)\)\s*\{.*?^\}", text, re.S | re.M):
        if "asm" not in m[0]:
            found[m[2]] = re.sub(r"\b(VEC\w+\()", r"G_\1", m[0].replace("C_", "G_"))
wanted = [c.split() for c in CALLS + NUMBERS if c.strip()]
used = [w[0] for w in wanted] + ["MTXRotRad", "MTXRotTrig"]
lost = [n for n in used if n not in found]
if lost:
    sys.exit("The checkout has no C version of " + ", ".join(lost))
code = ["""#include <math.h>
#include <stdio.h>
#include <string.h>
typedef float f32; typedef unsigned u32; typedef int s32; typedef unsigned char u8; typedef f32 Mtx[3][4]; typedef f32 Mtx44[4][4]; typedef f32 (*MtxPtr)[4]; typedef f32 (*Mtx44Ptr)[4];
typedef struct { f32 x, y, z; } Vec; typedef Vec Point3d; typedef Vec* VecPtr; typedef struct { f32 x, y, z, w; } Quaternion;
#define ASSERTMSGLINE(...)
#define ASSERTMSG1LINE(...)
#define ASSERTLINE(...)
#define MTXDegToRad(a) ((a) * 0.01745329252f)
static unsigned seed = 9;
static f32 u(f32 lo, f32 hi) { seed = seed * 1664525u + 1013904223u; return lo + (hi - lo) * (f32)(seed >> 8) / 16777216.0f; }
static double worst; static int checks, failed;
static void same(const char* n, const f32* a, const f32* b, int k) {
  double big = 1; for (int i = 0; i < k; i++) big = fmax(big, fabs(b[i]));
  if (big > 1e3) return;  /* a matrix that hardly has an inverse */
  for (int i = 0; i < k; i++) { const double e = fabs((double)a[i] - b[i]) / big; checks++; if (e > worst) worst = e; if (!(e < 2e-4) && failed++ < 20) printf("  FAIL %s, number %d: %.9g, the console's %.9g\\n", n, i, a[i], b[i]); }
}"""]
for n in dict.fromkeys(["MTXRotTrig"] + used):
    head = re.match(r"(.*?)\{", found[n], re.S)[1].strip()
    code += [head + ";", head.replace("G_", "C_") + ";"]
code += [found[n] for n in dict.fromkeys(["MTXRotTrig"] + used)]
code.append("int main(void) {\n  for (int n = 0; n < 5000; n++) {\n    f32 one[16], two[16];")
MAKE = {"m": "Mtx {0}; for (int i = 0; i < 12; i++) {0}[0][i] = u(-3, 3);", "v": "Vec {0} = {{u(.3f, 4), u(-4, 4), u(-4, 4)}};",
        "q": "Quaternion {0} = {{u(-2, 2), u(-2, 2), u(-2, 2), u(.2f, 2)}};", "f": "f32 {0} = u(-3, 3);", "s": "f32 {0} = u(0, 1);",
        "p": "Quaternion {0}; {{ Vec a = {{u(.3f, 4), u(-4, 4), u(-4, 4)}}; G_QUATRotAxisRad(&{0}, &a, u(-3, 3)); }}",
        "t": "Mtx {0}; {{ Vec a = {{u(.3f, 4), u(-4, 4), u(-4, 4)}}; G_MTXRotAxisRad({0}, &a, u(-3, 3)); }}",
        "a": "f32 {0} = u(1, 1.5f) * (f32)(1 + {1});", "b": "f32 {0} = u(20, 120);"}
for name, *kinds in wanted:
    size = {"M": 12, "r": 12, "4": 16, "V": 3, "Q": 4}
    out_kind = next((k for k in kinds if k in size), None)
    make = " ".join(MAKE[k].format(f"x{i}", i) for i, k in enumerate(kinds) if k not in size)
    if out_kind is None:
        args = ", ".join(f"&x{i}" for i in range(len(kinds)))
        code.append(f"    {{ {make} one[0] = C_{name}({args}); two[0] = G_{name}({args}); same(\"{name}\", one, two, 1); }}")
        continue

    def call(who, into):
        a = [{"M": f"(void*){into}", "r": f"(void*){into}", "4": f"(void*){into}", "V": f"(void*){into}", "Q": f"(void*){into}"}.get(k)
             or ("&" if k in "vqp" else "") + f"x{i}" for i, k in enumerate(kinds)]
        return f"{who}_{name}({', '.join(a)})"
    start = "memset(one, 0, sizeof one); memset(two, 0, sizeof two);"
    code.append(f"    {{ {make} {start} {call('C', 'one')}; {call('G', 'two')}; same(\"{name}\", one, two, {size[out_kind]}); }}")
code.append("""    { const char axis = "xyzXYZ"[n % 6]; const f32 a = u(-6, 6); C_MTXRotRad((void*)one, axis, a); G_MTXRotRad((void*)two, axis, a); same("MTXRotRad", one, two, 12); }
  }
  printf("%d numbers compared, %d failed; at most %.2g off\\n", checks, failed, worst);
  return failed != 0;
}""")
src = os.path.join(out, "compare_matrix.c")
open(src, "w").write("\n".join(code) + "\n")
exe = os.path.join(out, "compare_matrix")
subprocess.check_call(["gcc", "-std=gnu11", "-O1", "-w", "-ffp-contract=off", src, OURS, "-lm", "-o", exe])
sys.exit(subprocess.call([exe]))
