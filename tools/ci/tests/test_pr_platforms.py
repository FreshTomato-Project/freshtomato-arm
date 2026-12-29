"""Regression tests for the advisory companion report."""

from pathlib import Path
import runpy
import unittest

review = runpy.run_path(str(Path(__file__).resolve().parents[1] / "compare-platforms.py"))["review"]


class CompanionTest(unittest.TestCase):
    def test_combinations(self):
        """Check presence, mode changes, prior drift and convergence."""
        old, new, different = ("100644", "a"), ("100755", "a"), ("100644", "b")
        for before, after, peer, label in [
            (old, old, different, None),
            (old, new, old, "Check matching change"),
            (old, new, new, "Already aligned"),
            (old, new, different, "Already different, review manually"),
            (old, new, None, "No peer file"),
            (None, new, None, "New here, absent there"),
            (None, new, old, "Added here, different file there"),
            (None, new, new, "Already aligned"),
            (old, None, old, "Check matching deletion"),
            (old, None, None, "Already aligned"),
            (old, None, different, "Already different, review deletion"),
        ]:
            with self.subTest(before=before, after=after, peer=peer):
                trees = [{"file": value} if value else {} for value in (before, after, peer)]
                self.assertEqual(review(*trees), {label: ["file"]} if label else {})


if __name__ == "__main__":
    unittest.main()
