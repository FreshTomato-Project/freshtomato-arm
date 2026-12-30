"""Regression tests for the advisory NVRAM diff."""

from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import runpy
import unittest

MODULE = runpy.run_path(str(Path(__file__).resolve().parents[1] / "review-nvram.py"))


def audit(old, new, migration=""):
    """Return report output for two small factory tables."""
    template = 'struct nvram_tuple router_defaults[] = {\n%s\n{ "keep", "0" },\n};'
    result = StringIO()
    with redirect_stdout(result):
        MODULE["report"](template % old, template % new, "", migration)
    return result.getvalue()


class ReviewTest(unittest.TestCase):
    def test_literal(self):
        message = audit('{ "vpn_server_eas", "a" },', '{ "vpns_eas", "b" },',
                        'migrate_nv("vpn_server_eas", "vpns_eas");')
        self.assertIn("Literal migrate_nv", message)
        self.assertIn("rc/format.c changed", message)

    def test_guess(self):
        message = audit('{ "my_enabled", "1" },', '{ "my_enable", "1" },',
                        '// migrate_nv("my_enabled", "my_enable");')
        self.assertIn("Possible rename", message)
        self.assertNotIn("Literal migrate_nv", message)

    def test_different_index(self):
        message = audit('{ "vpn_client1_enable", "1" },', '{ "vpn_client2_enable", "1" },')
        self.assertNotIn("Possible rename", message)

    def test_ambiguous(self):
        message = audit('{ "service_flag", "0" },', '{ "service_flags", "0" },\n{ "service_flagx", "0" },')
        self.assertNotIn("Possible rename", message)

    def test_values(self):
        message = audit('{ "passwd", "old_secret" },', '{ "passwd", "new_secret" },')
        self.assertIn("changed defaults 1", message)
        self.assertNotIn("secret", message)

    def test_comments(self):
        self.assertIn("changed defaults 0", audit('{ "x", "yes" },', '{ "x", "yes" }, /* comment */'))

    def test_indexed(self):
        source = ('#define WAN(i) ' + chr(92) + '\n{ "wan" #i "_ip", "auto" },\n'
                  'struct nvram_tuple router_defaults[] = {\nWAN(2)\nWAN(3)\n};')
        entries = MODULE["defaults"](source)
        self.assertEqual({name for _, name in entries}, {"wan2_ip", "wan3_ip"})


if __name__ == "__main__":
    unittest.main()
