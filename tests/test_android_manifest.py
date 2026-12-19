import tempfile
import unittest
from pathlib import Path
import xml.etree.ElementTree as ET

from tools.android_manifest import ANDROID, render

SOURCE = Path(__file__).resolve().parents[1] / "platforms/android/AndroidManifest.xml"


class AndroidVersionTest(unittest.TestCase):
    def version(self, **env):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "manifest.xml"
            render(SOURCE, path, env)
            root = ET.parse(path).getroot()
            return tuple(root.attrib[f"{{{ANDROID}}}version{field}"] for field in ("Code", "Name"))

    def test_local(self):
        self.assertEqual(self.version(), ("1", "0.1.0"))

    def test_ci(self):
        self.assertEqual(self.version(GITHUB_RUN_NUMBER="30"), ("31", "dev.30"))
        for name in ("0.1.0-beta.1", "0.1.0"):
            self.assertEqual(self.version(GITHUB_RUN_NUMBER="31", GITHUB_REF="refs/tags/v" + name),
                             ("32", name))

    def test_invalid(self):
        for tag, number in (("vlatest", "1"), ("v1.2.3", "2100000000")):
            with self.assertRaises(ValueError):
                self.version(GITHUB_RUN_NUMBER=number, GITHUB_REF="refs/tags/" + tag)
