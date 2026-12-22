#!/usr/bin/env python3
"""Tests for scripts/changelog.py (CHANGELOG.md parsing and the release check)."""

import io
import json
import os
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
if SCRIPT_DIR not in sys.path:
    sys.path.insert(0, SCRIPT_DIR)

import changelog  # noqa: E402

GOOD = """# Changelog

Intro text.

## [0.2.0](https://github.com/PunderWorks/WirelessCANClient/releases/tag/v0.2.0) - 2027-01-10

### Added
- A thing.

```
## not a heading, it's in a code block
```

## 0.1.0 - 2026-12-21

### Fixed
- Another thing.
"""


class ParseTest(unittest.TestCase):
    def test_reads_entries_in_order(self):
        entries = changelog.parse(GOOD)
        self.assertEqual([e.version for e in entries], ["0.2.0", "0.1.0"])
        self.assertEqual(entries[0].date, "2027-01-10")
        self.assertEqual(entries[1].date, "2026-12-21")

    def test_heading_in_code_fence_stays_in_the_body(self):
        body = changelog.notes(GOOD, "0.2.0")
        self.assertIn("## not a heading", body)
        self.assertTrue(body.startswith("### Added"))
        self.assertTrue(body.endswith("```"))

    def test_notes_accepts_a_tag(self):
        self.assertEqual(changelog.notes(GOOD, "v0.1.0"), "### Fixed\n- Another thing.")

    def test_notes_for_a_missing_version_is_none(self):
        self.assertIsNone(changelog.notes(GOOD, "9.9.9"))

    def test_crlf(self):
        self.assertEqual(changelog.notes(GOOD.replace("\n", "\r\n"), "0.1.0"),
                         "### Fixed\n- Another thing.")

    def test_a_stray_level_two_heading_is_an_error(self):
        with self.assertRaises(ValueError):
            changelog.parse("## [1.0.0] - 2026-01-01\n\nx\n\n## Notes\n")


class ProblemsTest(unittest.TestCase):
    def test_good_changelog_passes(self):
        self.assertEqual(changelog.problems(GOOD, "0.2.0"), [])

    def test_missing_entry_for_the_version(self):
        found = changelog.problems(GOOD, "0.2.1")
        self.assertEqual(len(found), 1)
        self.assertIn("no entry for 0.2.1", found[0])
        self.assertIn("library.json", found[0])

    def test_entry_needs_a_date(self):
        text = "## [1.1.0](link)\n\n- x\n\n## 1.0.0 - 2026-01-01\n\n- y\n"
        found = changelog.problems(text, "1.1.0")
        self.assertEqual(len(found), 1)
        self.assertIn("needs a date", found[0])

    def test_bad_date(self):
        text = "## 1.1.0 - December 19\n\n- x\n"
        self.assertIn("needs a date", changelog.problems(text, "1.1.0")[0])

    def test_empty_entry(self):
        text = "## 1.1.0 - 2026-12-19\n\n## 1.0.0 - 2026-01-01\n\n- y\n"
        self.assertIn("has no notes", changelog.problems(text, "1.1.0")[0])

    def test_entries_newest_first(self):
        text = "## 1.0.0 - 2026-01-01\n\n- y\n\n## 1.1.0 - 2026-12-19\n\n- x\n"
        self.assertIn("newest first", changelog.problems(text, "1.1.0")[0])

    def test_versions_compare_as_numbers(self):
        text = "## 0.10.0 - 2027-02-01\n\n- y\n\n## 0.9.0 - 2027-01-01\n\n- x\n"
        self.assertEqual(changelog.problems(text, "0.10.0"), [])

    def test_duplicate_version(self):
        text = "## 1.1.0 - 2026-12-19\n\n- x\n\n## 1.1.0 - 2026-12-18\n\n- y\n"
        found = changelog.problems(text, "1.1.0")
        self.assertTrue(any("appears twice" in p for p in found))

    def test_unreleased_section_is_refused(self):
        for heading in ("## Unreleased", "## [Unreleased]", "## unreleased - 2026-12-19"):
            text = heading + "\n\n- x\n\n## 1.1.0 - 2026-12-19\n\n- y\n"
            found = changelog.problems(text, "1.1.0")
            self.assertEqual(len(found), 1, heading)
            self.assertIn("no 'Unreleased' section", found[0])

    def test_unreleased_inside_a_code_fence_is_just_text(self):
        text = "## 1.1.0 - 2026-12-19\n\n```\n## Unreleased\n```\n"
        self.assertEqual(changelog.problems(text, "1.1.0"), [])

    def test_malformed_heading_is_reported_not_raised(self):
        found = changelog.problems("## Notes\n", "1.0.0")
        self.assertEqual(len(found), 1)
        self.assertIn("isn't a release heading", found[0])


class LibraryVersionTest(unittest.TestCase):
    def _write(self, manifest):
        d = tempfile.mkdtemp()
        with open(os.path.join(d, "library.json"), "w", encoding="utf-8") as f:
            json.dump(manifest, f)
        return d

    def test_reads_the_version(self):
        self.assertEqual(changelog.library_version(self._write({"version": "1.2.3"})), "1.2.3")

    def test_refuses_a_missing_or_odd_version(self):
        for manifest in ({}, {"version": "1.2"}, {"version": "v1.2.3"}):
            with self.assertRaises(ValueError, msg=manifest):
                changelog.library_version(self._write(manifest))


class RepoChangelogTest(unittest.TestCase):
    """The real CHANGELOG.md passes the check CI runs."""

    def test_repo_changelog_has_an_entry_for_library_json(self):
        version = changelog.library_version()
        self.assertEqual(changelog.problems(changelog.read(), version), [])


class MainTest(unittest.TestCase):
    def test_check_passes_on_the_repo(self):
        with redirect_stdout(io.StringIO()):
            self.assertEqual(changelog.main(["check"]), 0)

    def test_notes_defaults_to_library_json(self):
        out = io.StringIO()
        with redirect_stdout(out):
            self.assertEqual(changelog.main(["notes"]), 0)
        expected = changelog.notes(changelog.read(), changelog.library_version())
        self.assertEqual(out.getvalue().rstrip("\n"), expected)

    def test_notes_for_a_missing_version(self):
        with redirect_stderr(io.StringIO()):
            self.assertEqual(changelog.main(["notes", "99.0.0"]), 1)

    def test_unknown_command(self):
        with redirect_stderr(io.StringIO()):
            self.assertEqual(changelog.main(["frobnicate"]), 2)


if __name__ == "__main__":
    unittest.main()
