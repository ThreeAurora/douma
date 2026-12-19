"""Render version metadata without changing the checked-in local build defaults."""
import os
from pathlib import Path
import re
import sys
import xml.etree.ElementTree as ET

ANDROID = "http://schemas.android.com/apk/res/android"
ET.register_namespace("android", ANDROID)


def render(source, destination, env):
    tree = ET.parse(source)
    root = tree.getroot()
    ref = env.get("GITHUB_REF", "")
    if ref.startswith("refs/tags/"):
        tag = ref.removeprefix("refs/tags/")
        if not re.fullmatch(r"v\d+\.\d+\.\d+(?:-[0-9A-Za-z]+(?:[.-][0-9A-Za-z]+)*)?", tag):
            raise ValueError("Expected a tag like v1.2.3 or v1.2.3-beta.1")
        name = tag[1:]
    elif env.get("GITHUB_RUN_NUMBER"):
        name = "dev." + env["GITHUB_RUN_NUMBER"]
    else:
        tree.write(destination, encoding="utf-8", xml_declaration=True)
        return

    # The original APK shipped with code 1. Re-running a job keeps its code.
    code = int(env["GITHUB_RUN_NUMBER"]) + 1
    if not 2 <= code <= 2_100_000_000:
        raise ValueError("Android versionCode out of range")
    root.set(f"{{{ANDROID}}}versionCode", str(code))
    root.set(f"{{{ANDROID}}}versionName", name)
    tree.write(destination, encoding="utf-8", xml_declaration=True)


if __name__ == "__main__":
    render(Path(sys.argv[1]), Path(sys.argv[2]), os.environ)
