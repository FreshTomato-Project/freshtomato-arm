"""Exercise the review summary using a temporary Git repository."""

from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest


class ReviewTest(unittest.TestCase):
    def git(self, *args):
        """Run Git only in the disposable repository."""
        subprocess.run(["git", *args], cwd=self.root, check=True)

    def write(self, name, text):
        """Populate a fixture path relative to the test repository."""
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")

    def test_summary(self):
        """Cover staged additions, unstaged edits, deletions and unusual names."""
        with tempfile.TemporaryDirectory() as directory:
            self.root = Path(directory)
            script = Path("tools/ci/review-pr.py")
            (self.root / script.parent).mkdir(parents=True)
            shutil.copyfile(Path(__file__).resolve().parents[1] / script.name, self.root / script)
            self.git("init", "-q")
            router = "release/src/router/"
            self.write(router + "rc/demo.c", "old  \n")
            self.write(router + "www/demo.asp", "page\n")
            self.git("add", ".")
            self.git("-c", "user.name=Test", "-c", "user.email=test@example.org", "commit", "-qm", "base")
            self.write(router + "patches/pkg/001.patch", "+context  \n")
            self.write("release/src-rt-6.x.4708/router/shared/defaults.c", "defaults\n")
            self.write("demo\n## heading.rej", "discard\n")
            self.git("add", ".")
            (self.root / router / "www/demo.asp").unlink()
            self.write(router + "rc/demo.c", "old  \nprivate text  \n")
            result = subprocess.check_output([sys.executable, script, "--base", "HEAD"],
                                             cwd=self.root, text=True)
            for item in ("3 added", "1 deleted", "1 changed", "Router services", "Web interface",
                         "Saved settings", "Package patches", "demo\\n## heading.rej", "demo.c:2:"):
                self.assertIn(item, result)
            for item in ("private text", "001.patch:", "demo.c:1:", "\n## heading"):
                self.assertNotIn(item, result)


if __name__ == "__main__":
    unittest.main()
