#!/usr/bin/env python3
"""Tests for tools/check_repo.py. All sample data is made up here."""

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / "tools"))
import check_repo  # noqa: E402


def at(offset, magic, size=0x200):
    data = bytearray(size)
    data[offset:offset + len(magic)] = magic
    return bytes(data)


class Blobs(unittest.TestCase):
    def refused(self, path, data, word):
        reasons = " | ".join(check_repo.check_blob(path, data))
        self.assertIn(word, reasons, path)

    def test_ordinary_source_is_allowed(self):
        for path in ("src/a.c", "src/a.cpp", "docs/a.md", "CMakeLists.txt",
                     "shaders/a.v.pica", "docs/a.tsv", ".gitignore",
                     "platform/n3ds/compat/game/a.h"):
            self.assertEqual(check_repo.check_blob(path, b"int x = 1;\n"), [], path)

    def test_every_signature_is_caught_under_an_innocent_name(self):
        for offset, magic, name in check_repo.SIGNATURES:
            self.refused("src/innocent.c", at(offset, magic), name)

    def test_unknown_binary(self):
        self.refused("src/a.c", bytes(range(256)), "binary file")

    def test_refused_kinds_even_when_text(self):
        for path in ("a.iso", "a.7z", "a.dol", "a.fsys", "a.png", "a.3dsx", "a.bin", "a"):
            self.refused(path, b"text\n", "not an allowed kind")

    def test_refused_places(self):
        for path in ("build/a.c", "x/Extracted/a.txt", "build-n3ds/a.txt", "orig/a.h",
                     "game/a.h", "platform/n3ds/game/a.h", "platform/n3ds/compat/game/orig/a.h"):
            self.refused(path, b"text\n", "build output or game files")

    def test_size_limit(self):
        line = b"// words\n"
        big = line * (check_repo.MAX_BYTES // len(line) + 1)
        self.refused("src/a.c", big, "the limit is")

    def test_embedded_tables(self):
        def table(n):
            return ("const u8 t[] = {" + "0x1F, " * n + "};").encode()
        self.assertEqual(check_repo.check_blob("a.c", table(256)), [])
        self.refused("a.c", table(2000), "table")
        commented = ("{" + "0x1F, /* n */\n" * 2000 + "}").encode()
        self.refused("a.c", commented, "table")
        self.refused("a.csv", b"1,2,3,4\n" * 500, "table")

    def test_encoded_blocks(self):
        self.refused("a.c", b'"' + b"QUJD" * 300 + b'"', "encoded")
        self.refused("a.c", b'"' + b"\\x1f" * 600 + b'"', "encoded")

    def test_personal_details(self):
        self.refused("a.md", b"write to someone" + b"@" + b"mail.test\n", "email")
        self.refused("a.md", b"C:\\" + b"Users\\someone\\x\n", "own computer")
        self.refused("a.md", b"/ho" + b"me/someone/x\n", "own computer")
        self.assertEqual(
            check_repo.check_blob("a.md", b"1+x@users.noreply.github.com\n"), [])


class Repository(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.root = Path(self.dir.name)
        self.git("init", "-q")
        self.write("a.c", b"int a;\n")
        self.commit()

    def git(self, *args):
        subprocess.run(["git", "-C", str(self.root), "-c", "user.name=test",
                        "-c", "user.email=test@example.com",
                        "-c", "commit.gpgsign=false", *args], check=True)

    def write(self, name, data):
        (self.root / name).write_bytes(data)

    def commit(self):
        self.git("add", "-A", "-f")
        self.git("commit", "-q", "-m", "test")

    def names(self, check):
        return [name for name, _ in check(self.root)[0]]

    def test_clean(self):
        self.assertEqual(self.names(check_repo.check_worktree), [])
        self.assertEqual(self.names(check_repo.check_history), [])

    def test_untracked_file_is_seen(self):
        self.write("new.iso", b"\0")
        self.assertIn("new.iso", self.names(check_repo.check_worktree))

    def test_forced_past_gitignore_is_seen(self):
        self.write(".gitignore", b"*.iso\n")
        self.write("new.iso", b"\0")
        self.assertEqual(self.names(check_repo.check_worktree), [])
        self.git("add", "-f", "new.iso")
        self.assertIn("new.iso", self.names(check_repo.check_worktree))

    def test_staged_content_is_checked_not_only_the_file_on_disk(self):
        self.write("a.c", b"\0binary")
        self.git("add", "a.c")
        self.write("a.c", b"int a;\n")
        self.assertIn("a.c", self.names(check_repo.check_worktree))

    def test_deleted_file_stays_caught_in_history(self):
        self.write("game.iso", b"\0")
        self.commit()
        (self.root / "game.iso").unlink()
        self.commit()
        self.assertEqual(self.names(check_repo.check_worktree), [])
        self.assertTrue(self.names(check_repo.check_history))

    def test_link_is_refused(self):
        (self.root / "b.c").symlink_to("a.c")
        self.assertIn("b.c", self.names(check_repo.check_worktree))


if __name__ == "__main__":
    unittest.main()
