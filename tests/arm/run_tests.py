#!/usr/bin/env python3
"""Run the PC's tests again as ARM11 code, in qemu-arm.

    run_tests.py BUILD_FOLDER

Finds what only goes wrong on that processor: plain char without a sign, numbers
at odd addresses, the stack switch written in ARM assembly, other rounding.
Needs arm-linux-gnueabihf-g++ and qemu-arm (packages g++-arm-linux-gnueabihf and
qemu-user). qemu forgives some odd addresses that the 3DS may not, it says
nothing about speed, and there is no 3DS around the processor.
"""
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
# Left out: tests of files that a PC program made (the second decoders), of the
# repository and the PC tools, and the two long math tests. math_fused was run once: right, in 4 minutes.
LEFT_OUT = "^repo|_header|_decoders?$|_other_processors$|^saves|^n3ds|^arm11|^texture_tool$|^math_(square_root|fused)$"
build = os.path.abspath(sys.argv[1])
jobs = ["--parallel", str(os.cpu_count() or 1)]
subprocess.check_call(["cmake", "-S", ROOT, "-B", build, "-DCMAKE_BUILD_TYPE=Release", "-DXD_DECOMP=",
                       "-DCMAKE_TOOLCHAIN_FILE=" + os.path.join(HERE, "linux.cmake")], stdout=subprocess.DEVNULL)
subprocess.check_call(["cmake", "--build", build, *jobs], stdout=subprocess.DEVNULL)
sys.exit(subprocess.run(["ctest", "--test-dir", build, *jobs, "--output-on-failure", "--no-tests=error", "-E", LEFT_OUT],
                        env=dict(os.environ, XD_RUN="qemu-arm")).returncode)
