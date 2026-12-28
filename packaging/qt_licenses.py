"""Writes packaging/licenses/Qt.txt: the notice for Qt, and the license of each part of others in it.

    python3 packaging/qt_licenses.py <unpacked qtbase-everywhere-src-x.y.z>

To be run for each new version of Qt that CI uses. We ship nothing of Qt but parts of qtbase.
"""
import json
import pathlib
import re
import sys

NOTICE = """\
Editions uses Qt {version} (the libraries Core, D-Bus, Gui, Print Support, Widgets and their plugins).
Copyright (C) The Qt Company Ltd. and other contributors.

Qt is used under the GNU Lesser General Public License, version 3 (LGPL-3.0.txt), which adds permissions to the
GNU General Public License, version 3 (GPL-3.0.txt). Editions itself has another license (Editions.txt).

Qt was not changed. Its source is at
https://download.qt.io/archive/qt/{minor}/{version}/submodules/
in the file qtbase-everywhere-src-{version}.tar.xz.

The Qt libraries are files of their own beside the program, and you may replace them with other ones that fit,
for example with your own build of this source. On macOS, sign the app again after that:
codesign --force --deep --sign - Editions.app

Qt contains the following parts of others.
"""
# Of the tests, or of libraries and systems that we do not ship.
UNUSED = ("testlib", "testinternal", "sqlite", "libpsl", "gradle", "3rdparty/android", "3rdparty/wasm")


def as_list(value):
    return value if isinstance(value, list) else [value] if value else []


def read(path):
    return path.read_text(encoding="utf-8", errors="replace").strip()


source = pathlib.Path(sys.argv[1])
version = re.search(r"\d+\.\d+\.\d+", source.resolve().name)[0]
parts = []
for file in (source / "src").rglob("qt_attribution.json"):
    if any(each in file.as_posix() for each in UNUSED):
        continue
    for part in as_list(json.loads(read(file), strict=False)):
        copyright = as_list(part.get("Copyright"))
        if "CopyrightFile" in part:
            copyright.append(read(file.parent / part["CopyrightFile"]))
        names = as_list(part.get("LicenseFiles")) + as_list(part.get("LicenseFile"))
        files = [file.parent / each for each in names] or [
            source / "LICENSES" / f"{each}.txt" for each in re.split(r" OR | AND ", part["LicenseId"])
        ]
        name = f"{part['Name']} {part.get('Version', '')}".strip()
        parts.append((name, part["LicenseId"], "\n".join(copyright), [read(each) for each in files]))

out = [NOTICE.format(version=version, minor=version.rpartition(".")[0])]
shown = {}
for name, license_id, copyright, texts in sorted(parts, key=lambda each: each[0].lower()):
    out.append(f"{'-' * 78}\n{name}\nLicense: {license_id}\n\n{copyright.strip()}\n")
    for text in texts:
        if text in shown:
            out.append(f'The text of the license is above, at "{shown[text]}".\n')
        else:
            shown[text] = name
            out.append(text + "\n")
target = pathlib.Path(__file__).parent / "licenses" / "Qt.txt"
target.write_text("\n".join(out), encoding="utf-8")
print(f"{target}: {len(parts)} parts")
