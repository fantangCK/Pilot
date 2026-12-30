import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from verify_module_release import RELEASES, inspect_module, verify_release, verify_target


class ModuleReleaseTests(unittest.TestCase):
    data = (b"\x7fELF\x02\x01".ljust(16, b"\0") + b"\x03\0\xb7\0").ljust(64, b"\0") + (
        b"@PILOT_META@id=video_modes;ver=1.2.3-test.1;caps=pm_hub=1@")
    tag = "video-modes-v1.2.3-test.1"
    filename = "pilot_video_modes.so"

    def setUp(self):
        self.info = inspect_module(self.data, "video_modes")
        self.entry = dict(self.info, modules=[self.filename], release_tag=self.tag,
                          releases=f"{RELEASES}/tag/{self.tag}",
                          download_url=f"{RELEASES}/download/{self.tag}/{self.filename}")

    def test_prerelease(self):
        verify_release(self.info, self.filename, self.tag, {"modules": [self.entry]})

    def test_reject_wrong_tag_and_stale_fields(self):
        with self.assertRaises(ValueError):
            verify_release(self.info, self.filename, "video-modes-v1.2.3", {"modules": [self.entry]})
        for field in self.entry:
            with self.subTest(field=field), self.assertRaises(ValueError):
                verify_release(self.info, self.filename, self.tag,
                               {"modules": [{**self.entry, field: "old"}]})

    def test_reject_invalid_metadata(self):
        for data in (self.data[:64], self.data * 2, self.data.replace(b"1.2.3", b"01.2.3"),
                     self.data.replace(b"video_modes", b"utils"), self.data[:-1]):
            with self.assertRaises(ValueError):
                inspect_module(data, "video_modes")


class TargetTests(unittest.TestCase):
    report = """
  1: 0000000000000100    20 FUNC   GLOBAL DEFAULT    8 pilot_module_init
  2: 0000000000000120     5 OBJECT GLOBAL DEFAULT    9 pilot_module_model_fx30
  3: 0000000000000000     0 FUNC   GLOBAL DEFAULT  UND close@GLIBC_2.17 (2)
Version needs section '.gnu.version_r' contains 1 entry:
  0x0010:   Name: GLIBC_2.17  Flags: none  Version: 2
"""

    def test_fx30_baseline_and_unversioned_module(self):
        verify_target(self.report, "fx30")
        verify_target(self.report.split("  3:")[0], "fx30")

    def test_fx30_policy_is_target_specific(self):
        for version in ("GLIBC_2.34", "GLIBC_2.38", "GLIBC_PRIVATE"):
            report = self.report + f"  0x0020:   Name: {version}  Flags: none  Version: 3\n"
            with self.subTest(version=version), self.assertRaisesRegex(ValueError, version):
                verify_target(report, "fx30")
            verify_target(report.replace("model_fx30", "model_a6700"), "a6700")

    def test_reject_wrong_or_ambiguous_exports(self):
        for report in (self.report.replace("fx30", "a7c2"),
                       self.report + "  4: 0000000000000300 5 OBJECT GLOBAL DEFAULT 9 pilot_module_model_a6700\n",
                       self.report.replace("FUNC", "OBJECT"),
                       self.report.replace("8 pilot_module_init", "UND pilot_module_init"),
                       self.report.replace("pilot_module_init", "pilot_module_init_extra"),
                       self.report.replace("GLOBAL DEFAULT", "LOCAL DEFAULT")):
            with self.subTest(report=report), self.assertRaises(ValueError):
                verify_target(report, "fx30")

    def test_reject_text_relocations(self):
        for tag in ("(TEXTREL)  0x0", "(FLAGS)  TEXTREL BIND_NOW"):
            with self.subTest(tag=tag), self.assertRaisesRegex(ValueError, "TEXTREL"):
                verify_target(self.report + tag, "fx30")
