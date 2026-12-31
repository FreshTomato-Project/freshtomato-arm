"""Check the supported literal v_port wrapper without running JavaScript."""

from pathlib import Path
import runpy
import tempfile
import unittest

port_limits = runpy.run_path(str(Path(__file__).resolve().parents[1] / 'check-form-fields.py'))['port_limits']


def parse(source):
    """Read port limits from a temporary tomato.js snippet."""
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory) / 'tomato.js'
        path.write_text(source)
        return port_limits(path)


class PortLimitsTest(unittest.TestCase):
    def test_literal_bounds(self):
        self.assertEqual(parse("function v_port(e, quiet) { return _v_range(e, quiet, 1, 0xFFFF, 'port'); }"),
                         (1, 65535))
        self.assertEqual(parse("function  v_port (input,silent) {\nreturn _v_range( input,silent,\n2 , 1024 , 'port'); }"),
                         (2, 1024))

    def test_unsupported(self):
        for arguments in ('quiet, e, 1, 65535', 'e, quiet, 1, MAX_PORT', 'e, quiet, 1, 65535 + 1'):
            with self.subTest(arguments=arguments), self.assertRaisesRegex(ValueError, 'cannot parse v_port'):
                parse("function v_port(e, quiet) { return _v_range(" + arguments + ", 'port'); }")


if __name__ == '__main__':
    unittest.main()
