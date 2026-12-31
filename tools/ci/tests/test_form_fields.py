"""Regression tests for the httpd save handler parser."""

from pathlib import Path
import runpy
import tempfile
import unittest

accepted = runpy.run_path(str(Path(__file__).resolve().parents[1] / 'check-form-fields.py'))['accepted']


def parse(handler):
    """Return the accepted fields from a temporary tomato.c fragment."""
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory) / 'tomato.c'
        path.write_text('static const nvset_t nvset_list[] = {\n\t{ "lan_proto", V_NONE },\n};\n' + handler)
        return accepted(path, False)[0]


class SaveHandlerTest(unittest.TestCase):
    def test_signatures(self):
        for args in ('int write', 'int write, nv_wifs_t *wifs', 'int write,\n\tnv_wifs_t *wifs'):
            with self.subTest(args=args):
                fields = parse('static int save_variables(int write);\n'
                               'static int other(void)\n{\n\twebcgi_get("unrelated");\n}\n'
                               'static int save_variables(' + args + ')\n{\n'
                               '\twebcgi_get("set_password_1");\n'
                               '\tfor (n = 0; n < 2; ++n) {\n'
                               '\t\tsnprintf(s, sizeof(s), "rrule%d", n);\n\t}\n}\n')
                self.assertEqual(fields, {'lan_proto', 'set_password_1', 'rrule0', 'rrule1'})

    def test_prototype_only(self):
        with self.assertRaisesRegex(ValueError, 'save_variables definition'):
            parse('static int save_variables(int write);\nstatic int other(void)\n{\n}\n')


if __name__ == '__main__':
    unittest.main()
