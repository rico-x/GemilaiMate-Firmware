#!/usr/bin/env python3
"""Tests for controller_protocols.py: python3 -m unittest scripts/test_controller_protocols.py"""

import contextlib
import hashlib
import importlib.util
import io
import unittest
import urllib.error
from pathlib import Path
from unittest import mock

spec = importlib.util.spec_from_file_location("controller_protocols", Path(__file__).with_name("controller_protocols.py"))
cp = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cp)

A = "1.10.0-11-g459b16fc"
B = "1.10.0-12-gabcdef12"


def image(version: str) -> bytes:
    """A controller image as far as the script reads it: ESP-IDF strings and the GaggiMate build version."""
    return b"\xe9" + b"\x00" * 40 + b"esp-idf: v4.4.7 38eeba213a\x00v4.4.7-dirty\x00" + f"\x00v{version}\x00".encode()


def releases(files: dict[str, bytes]):
    def fetch(url: str) -> bytes:
        name = url.removeprefix(cp.DOWNLOAD)
        if name not in files:
            raise AssertionError(f"unexpected download {url}")
        if files[name] is None:
            raise urllib.error.HTTPError(url, 404, "Not Found", None, None)
        return files[name]

    return fetch


def run(function, *args):
    out, err = io.StringIO(), io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        code = function(*args)
    return code, out.getvalue(), err.getvalue()


@mock.patch.object(cp, "commit_of", lambda version: "commit")
@mock.patch.object(cp, "protocol_at", lambda commit: 16)
class AddNightly(unittest.TestCase):
    def test_mixed_publication_fails_without_an_entry(self):
        files = {"nightly/version.txt": f"v{A}\n".encode(), "nightly/board-firmware.bin": image(B)}
        with mock.patch.object(cp, "fetch", releases(files)):
            code, out, err = run(cp.add, "nightly")
        self.assertEqual(code, 1)
        self.assertEqual(out, "")
        self.assertIn(B, err)

    def test_image_without_a_version_fails(self):
        files = {"nightly/version.txt": f"v{A}\n".encode(), "nightly/board-firmware.bin": b"\xe9truncated"}
        with mock.patch.object(cp, "fetch", releases(files)):
            code, out, _ = run(cp.add, "nightly")
        self.assertEqual((code, out), (1, ""))

    def test_consistent_publication_prints_one_image(self):
        files = {"nightly/version.txt": f"v{A}\n".encode(), "nightly/board-firmware.bin": image(A)}
        with mock.patch.object(cp, "fetch", releases(files)):
            code, out, _ = run(cp.add, "nightly")
        self.assertEqual(code, 0)
        self.assertEqual(out.strip(), f'{{"{A}", 16, "{hashlib.sha256(image(A)).hexdigest()}"}},')

    def test_stable_release(self):
        files = {"v1.10.1/board-firmware.bin": image("1.10.1")}
        with mock.patch.object(cp, "fetch", releases(files)):
            code, out, _ = run(cp.add, "v1.10.1")
        self.assertEqual(code, 0)
        self.assertIn('"1.10.1", 16,', out)

    def test_stable_tag_with_a_nightly_image_fails(self):
        files = {"v1.10.1/board-firmware.bin": image("1.10.1-3-g1234567")}
        with mock.patch.object(cp, "fetch", releases(files)):
            code, out, _ = run(cp.add, "v1.10.1")
        self.assertEqual((code, out), (1, ""))


@mock.patch.object(cp, "commit_of", lambda version: "commit")
@mock.patch.object(cp, "protocol_at", lambda commit: 16)
class CheckList(unittest.TestCase):
    def check(self, entries, files):
        header = "\n".join(f'    {{"{v}", {p}, "{s}"}},' for v, p, s in entries)
        with mock.patch.object(cp, "fetch", releases(files)), mock.patch.object(cp, "HEADER", mock.Mock(read_text=lambda: header)):
            return run(cp.check)

    def test_nightly_that_moved_on_is_skipped(self):
        code, out, _ = self.check([(A, 16, hashlib.sha256(image(A)).hexdigest())], {"nightly/board-firmware.bin": image(B)})
        self.assertEqual(code, 0)
        self.assertIn("nightly moved on", out)

    def test_unpublished_nightly_is_skipped(self):
        code, out, _ = self.check([(A, 16, hashlib.sha256(image(A)).hexdigest())], {"nightly/board-firmware.bin": None})
        self.assertEqual(code, 0)
        self.assertIn("not published", out)

    def test_unpublished_stable_release_fails(self):
        files = {"v1.10.0/board-firmware.bin": None}
        code, out, _ = self.check([("1.10.0", 16, hashlib.sha256(image("1.10.0")).hexdigest())], files)
        self.assertEqual(code, 1)
        self.assertIn("IMAGE MISMATCH", out)

    def test_replaced_stable_image_fails(self):
        files = {"v1.10.0/board-firmware.bin": image("1.10.0") + b"changed"}
        code, out, _ = self.check([("1.10.0", 16, hashlib.sha256(image("1.10.0")).hexdigest())], files)
        self.assertEqual(code, 1)
        self.assertIn("IMAGE MISMATCH", out)

    def test_listed_protocol_must_match_the_source(self):
        files = {"v1.10.0/board-firmware.bin": image("1.10.0")}
        code, out, _ = self.check([("1.10.0", 17, hashlib.sha256(image("1.10.0")).hexdigest())], files)
        self.assertEqual(code, 1)
        self.assertIn("MISMATCH: listed 17", out)


if __name__ == "__main__":
    unittest.main()
