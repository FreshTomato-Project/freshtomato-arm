"""Test the firmware size CLI with disposable sparse files."""

from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

SCRIPT = Path(__file__).resolve().parents[1] / "image-size.py"


class SizeTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.image("freshtomato-a.trx", 100)

    def image(self, name, size):
        """Create an empty or sparse file of the requested length."""
        with (self.root / name).open("wb") as file:
            file.truncate(size)

    def cli(self, *args, code=0):
        """Run the actual CLI and verify its exit status."""
        result = subprocess.run([sys.executable, SCRIPT, *args], cwd=self.root, text=True,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.assertEqual(result.returncode, code, result.stdout)
        return result.stdout

    def test_limit(self):
        self.assertIn("OVER LIMIT", self.cli("freshtomato-a.trx", "--limit", "99", code=1))
        self.cli("freshtomato-a.trx", "--limit", "100")
        self.cli(".", "--limit", "100", code=2)

    def test_growth(self):
        self.image("old.trx", 90)
        args = ["freshtomato-a.trx", "--baseline", "old.trx", "--max-growth"]
        self.assertIn("+10", self.cli(*args, "10"))
        self.assertIn("GROWTH", self.cli(*args, "9", code=1))

    def test_snapshot(self):
        self.cli(".", "--save", "old.json")
        self.image("freshtomato-a.trx", 70)
        self.cli(".", "--save", "old.json", code=2)
        self.assertIn("-30", self.cli(".", "--baseline", "old.json"))

    def test_tags(self):
        for folder, tag, size in [("old", "2026.6", 26673152), ("new", "2026.6.005-samba-0019", 26546176)]:
            (self.root / folder).mkdir()
            self.image(f"{folder}/freshtomato-RT-N66U-RTAC-{tag}-AIO-64K.trx", size)
        self.assertIn("-126976", self.cli("new", "--baseline", "old", "--tag", "2026.6.005-samba-0019",
                                         "--base-tag", "2026.6"))
        self.cli("new", "--baseline", "old", code=1)
        self.cli("new", "--tag", "wrong", code=2)

    def test_limits(self):
        limits = self.root / "limits.json"
        limits.write_text('{"freshtomato-a.trx": 101}')
        self.image("freshtomato-b.chk", 50)
        self.assertIn("NO LIMIT", self.cli(".", "--limits", "limits.json", code=1))
        for bad in ['{"a":1,"a":2}', '{"a":true}', '{"a":-1}', '{}']:
            limits.write_text(bad)
            self.cli(".", "--limits", "limits.json", code=2)

    def test_unpaired(self):
        self.cli(".", "--save", "old.json")
        self.image("freshtomato-b.bin", 50)
        self.assertIn("UNPAIRED", self.cli(".", "--baseline", "old.json", "--max-growth", "1", code=1))

    def test_formats(self):
        self.image("other.chk", 90)
        self.cli("freshtomato-a.trx", "--baseline", "other.chk", code=2)
        self.image("linux-lzma.trx", 30)
        self.assertNotIn("linux-lzma", self.cli("."))
        self.image("freshtomato-a.trx", 0)
        self.cli(".", code=2)


if __name__ == "__main__":
    unittest.main()
