"""What the compiler makes of a structure: reads debug information through readelf.

Used by the layout check. Gives, for each byte of a type, what is stored there:
  b  one byte or a bit field inside one      h  half of a 16-bit number
  w  part of a 32-bit number or float         p  part of a pointer
  r  kept in the console's byte order: the game reads it through its own helpers
  .  a gap the compiler left
"""
import re, subprocess

DIE = re.compile(r"^ <(\w+)><(\w+)>: Abbrev Number: \d+(?: \((DW_TAG_\w+)\))?")
ATTR = re.compile(r"^\s+<\w+>\s+(DW_AT_\w+)\s*: (.*)")


class Unit:
    """All the debug entries of one object file."""

    def __init__(self, path):
        self.dies, stack = {}, []
        text = subprocess.run(["readelf", "--debug-dump=info", path], capture_output=True, text=True, check=True).stdout
        die = None
        for line in text.splitlines():
            m = DIE.match(line)
            if m:
                die = None
                if m.group(3):
                    level = int(m.group(1))
                    die = {"at": int(m.group(2), 16), "tag": m.group(3)[7:], "in": []}
                    self.dies[die["at"]] = die
                    del stack[level:]
                    if stack:
                        stack[-1]["in"].append(die)
                    stack.append(die)
                continue
            m = ATTR.match(line)
            if m and die is not None:
                die[m.group(1)[6:]] = m.group(2).strip()

    def name(self, die):
        return re.sub(r"^\(indirect [^)]*\): ", "", die.get("name", ""))

    def type_of(self, die):
        m = re.match(r"<0x(\w+)>", die.get("type", ""))
        return self.dies[int(m.group(1), 16)] if m else None

    def bare(self, die):
        while die is not None and die["tag"] in ("typedef", "const_type", "volatile_type"):
            die = self.type_of(die)
        return die

    def variables(self, wanted):
        for d in self.dies.values():
            if d["tag"] == "variable" and self.name(d) in wanted:
                yield self.name(d), self.bare(self.type_of(d)) if "type" in d else None

    def structs(self, wanted):
        for d in self.dies.values():
            if d["tag"] in ("structure_type", "class_type", "typedef") and self.name(d) in wanted and "declaration" not in d:
                b = self.bare(d)
                if b is not None and "byte_size" in b:
                    yield self.name(d), b

    def size(self, die):
        die = self.bare(die)
        if die["tag"] in ("pointer_type", "reference_type"):
            return 4
        if die["tag"] == "array_type":
            n = 1
            for r in die["in"]:
                if r["tag"] == "subrange_type":
                    n *= int(r["count"], 0) if "count" in r else int(r.get("upper_bound", "-1"), 0) + 1
            return n * self.size(self.type_of(die))
        return int(die["byte_size"], 0)

    def layout(self, die):
        """One letter for each byte."""
        die = self.bare(die)
        tag, size = die["tag"], self.size(die)
        if tag == "pointer_type":
            return "p" * 4
        if tag == "array_type":
            one = self.layout(self.type_of(die))
            return one * (size // len(one)) if one else ""
        if tag in ("base_type", "enumeration_type"):
            return {1: "b", 2: "hh", 4: "wwww"}[size]
        if self.name(die).startswith("gc_be") or self.name(die).startswith("gc_ptr32"):
            return "r" * size
        out = ["."] * size
        for m in die["in"]:
            if m["tag"] == "inheritance" or (m["tag"] == "member" and "data_member_location" in m or m["tag"] == "member" and tag == "union_type"):
                at = int(m.get("data_member_location", "0"), 0)
                t = self.type_of(m)
                bits = m.get("bit_size")
                if bits:
                    unit, first = self.size(t), int(m.get("data_bit_offset", "-1"), 0)
                    if first < 0:  # older form: counted from the top of the unit
                        first = at * 8 + unit * 8 - int(m["bit_offset"], 0) - int(bits, 0)
                    low, high = first // 8, (first + int(bits, 0) - 1) // 8
                    part = {i: "b" if low == high else "?" for i in range(low, high + 1)}
                else:
                    part = {at + i: c for i, c in enumerate(self.layout(t))}
                for i, c in part.items():
                    if c != "." and out[i] not in (".", c):
                        c = "?"  # two members disagree
                    if c != ".":
                        out[i] = c
        return "".join(out)


def short(layout):
    """bbbbhhwwww -> 4b h w"""
    out, i, width = [], 0, {"h": 2, "w": 4, "p": 4}
    while i < len(layout):
        c, j = layout[i], i
        while j < len(layout) and layout[j] == c:
            j += 1
        n = (j - i) / width.get(c, 1)
        out.append(("%g" % n if n != 1 else "") + c)
        i = j
    return " ".join(out)
