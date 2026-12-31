#!/usr/bin/env python3
"""Does every C++ file bring in the standard headers that it uses?

One compiler's headers include each other where another's don't, so a missing one
can go unseen here and stop the build for the 3DS. A file may count on the
port's own headers, but not on what a standard header happens to bring along.
"""
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
STD = r"\bstd::(?:%s)\b"
USES = {  # C's headers under either name
    "algorithm": STD % ("max|min|minmax|clamp|sort|stable_sort|partial_sort|nth_element|fill|fill_n|copy|copy_n|copy_if|copy_backward|"
                        "move_backward|find|find_if|count|count_if|equal|mismatch|search|lower_bound|upper_bound|binary_search|"
                        "equal_range|any_of|all_of|none_of|for_each|transform|generate|remove|remove_if|unique|reverse|rotate|"
                        "partition|max_element|min_element|minmax_element|swap_ranges|replace|includes|merge|lexicographical_compare"),
    "array": STD % "array",
    "cmath": STD % "abs|fabs|sqrt|floor|ceil|round|lround|pow|exp|log|log2|log10|sin|cos|tan|atan2|fmod|hypot|isnan|isfinite|fma"
             + r"|\b(?:fabsf|sqrtf|floorf|ceilf|roundf|lroundf|powf|expf|sinf|cosf|tanf|acosf|atan2f)\(",
    "cstdint": r"\bu?int(?:8|16|32|64)_t\b|\buintptr_t\b",
    "cstdio": r"\b(?:printf|fprintf|snprintf|fopen|fread|fwrite|puts)\(",
    "cstdlib": r"(?<![>.])(?<!void )\b(?:malloc|calloc|realloc|abort|exit|atoi|strtol|strtoul)\(",
    "cstring": r"\b(?:memcpy|memset|memmove|memcmp|strlen|strcmp|strncmp|strstr|strchr)\(",
    "functional": STD % "function",
    "limits": STD % "numeric_limits",
    "map": STD % "map|multimap",
    "memory": STD % "unique_ptr|shared_ptr|make_unique|make_shared",
    "mutex": STD % "mutex|lock_guard|unique_lock",
    "new": STD % "nothrow|bad_alloc",
    "numeric": STD % "accumulate|iota",
    "set": STD % "set|multiset",
    "string": STD % "string|to_string|stoi",
    "thread": STD % "thread",
    "type_traits": STD % r"is_same|is_same_v|enable_if_t|remove_reference_t|conditional_t|decay_t",
    "unordered_map": STD % "unordered_map",
    "unordered_set": STD % "unordered_set",
    "utility": STD % "pair|make_pair|swap|exchange|forward",
    "vector": STD % "vector",
}
C_NAMES = {"stdint.h": "cstdint", "string.h": "cstring", "math.h": "cmath", "stdio.h": "cstdio", "stdlib.h": "cstdlib"}
FOLDERS = [os.path.join(d, s) for d, subs in (("platform/n3ds", None), ("tests", None), ("tools", None))
           for s in sorted(os.listdir(os.path.join(ROOT, d))) if os.path.isdir(os.path.join(ROOT, d, s))]


def text(path):
    with open(os.path.join(ROOT, path), encoding="utf-8") as f:
        return f.read()


def headers(path, seen):
    """The standard headers that a file and the port's own headers under it name."""
    if path in seen:
        return set()
    seen.add(path)
    out = set()
    for name in re.findall(r'^\s*#\s*include\s*["<]([^">]+)[">]', text(path), re.M):
        for folder in [os.path.dirname(path), *FOLDERS]:
            own = os.path.normpath(os.path.join(folder, name))
            if os.path.isfile(os.path.join(ROOT, own)):
                out |= headers(own, seen)
                break
        else:
            out.add(C_NAMES.get(name, name))
            if name in ("3ds.h", "citro3d.h"):
                out.add("cstdint")
    return out


def main():
    bad = files = 0
    for top in ("platform", "tests", "tools"):
        for folder, _, names in os.walk(os.path.join(ROOT, top)):
            for name in names:
                path = os.path.relpath(os.path.join(folder, name), ROOT)
                if not name.endswith(".cpp") or "game_source" in path or "texp_census" in path:
                    continue
                files += 1
                code = re.sub(r'"(?:\\.|[^"\\\n])*"', '""', re.sub(r"//[^\n]*|/\*.*?\*/", "", text(path), flags=re.S))
                have = headers(path, set())
                for header, uses in USES.items():
                    m = re.search(uses, code)
                    if m and header not in have:
                        bad += 1
                        print(f"{path} uses {m[0].rstrip('(')} without <{header}>")
    print(f"{files} C++ files, {bad} missing headers")
    return 1 if bad or not files else 0


if __name__ == "__main__":
    sys.exit(main())
