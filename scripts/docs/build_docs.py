"""Builds the documentation site: the guides in docs/ with MkDocs and the API reference from the public headers with Doxygen.

Tools go to cmake-build/docs, so nothing is installed system-wide: a virtual environment with the packages of requirements.txt
and, unless a doxygen of the pinned version is on the path, its release archive, whose checksum is verified.
"""

import argparse
import hashlib
import os
import platform
import re
import shutil
import subprocess
import sys
import urllib.request
import venv
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCRIPTS = ROOT / "scripts/docs"
DOCS = ROOT / "docs"
BUILD = ROOT / "cmake-build/docs"
API = BUILD / "api"
SITE = BUILD / "site"

# 1.18.0 reads out of bounds and crashes at random, see https://github.com/doxygen/doxygen/issues/12326
DOXYGEN_VERSION = "1.17.0"
DOXYGEN_URL = (
    f"https://github.com/doxygen/doxygen/releases/download/Release_{DOXYGEN_VERSION.replace('.', '_')}/"
    f"doxygen-{DOXYGEN_VERSION}.windows.x64.bin.zip"
)
DOXYGEN_SHA256 = "94594407c4cbca3049d76aacbb05d4a6f7d0f4e93c0de410b825d25ca5621c83"

GUIDE_LINK = re.compile(r"@guide\{([^,}]+),")


class DocsError(RuntimeError):
    pass


def run(command: list, **kwargs) -> subprocess.CompletedProcess:
    return subprocess.run([str(argument) for argument in command], cwd=ROOT, **kwargs)


def find_doxygen() -> Path:
    installed = shutil.which("doxygen")
    if installed:
        version = run([installed, "--version"], capture_output=True, text=True).stdout.split()
        if version and version[0] == DOXYGEN_VERSION:
            return Path(installed)

    directory = BUILD / f"doxygen-{DOXYGEN_VERSION}"
    executable = directory / "doxygen.exe"
    if executable.is_file():
        return executable

    if platform.system() != "Windows":
        raise DocsError(f"Install doxygen {DOXYGEN_VERSION} and put it on the path")

    print(f"Downloading {DOXYGEN_URL}", flush=True)
    archive = BUILD / "doxygen.zip"
    archive.parent.mkdir(parents=True, exist_ok=True)
    urllib.request.urlretrieve(DOXYGEN_URL, archive)
    if hashlib.sha256(archive.read_bytes()).hexdigest() != DOXYGEN_SHA256:
        archive.unlink()
        raise DocsError("The checksum of the downloaded doxygen archive does not match")

    with zipfile.ZipFile(archive) as contents:
        contents.extractall(directory)
    archive.unlink()
    return executable


def find_python() -> Path:
    """Returns the interpreter of the virtual environment, which is updated when requirements.txt changes."""
    directory = BUILD / "venv"
    python = directory / ("Scripts/python.exe" if os.name == "nt" else "bin/python")
    requirements = SCRIPTS / "requirements.txt"
    stamp = directory / "requirements.stamp"
    if python.is_file() and stamp.is_file() and stamp.read_bytes() == requirements.read_bytes():
        return python

    print("Installing MkDocs into cmake-build/docs/venv", flush=True)
    if not python.is_file():
        venv.create(directory, with_pip=True)
    run([python, "-m", "pip", "install", "--quiet", "--disable-pip-version-check", "-r", requirements], check=True)
    stamp.write_bytes(requirements.read_bytes())
    return python


def input_directories(doxyfile: str) -> list[Path]:
    value = re.search(r"^INPUT\s*=((?:.*\\\n)*.*)$", doxyfile, re.MULTILINE).group(1)
    return [ROOT / path for path in value.replace("\\\n", " ").split()]


def find_broken_guide_links(directories: list[Path]) -> list[str]:
    broken = []
    for directory in directories:
        for header in sorted(directory.rglob("*.h")):
            text = header.read_text(encoding="utf-8-sig", errors="replace")
            for match in GUIDE_LINK.finditer(text):
                if not (DOCS / f"{match.group(1)}.md").is_file():
                    line = text.count("\n", 0, match.start()) + 1
                    broken.append(f"{header.relative_to(ROOT).as_posix()}:{line}: no page docs/{match.group(1)}.md")
    return broken


def write_layout(doxygen: Path) -> Path:
    """Writes the default layout of doxygen with the menu of DoxygenNavigation.xml, which links back to the guides."""
    layout = API / "layout.xml"
    run([doxygen, "-l", layout], check=True)
    navigation = (SCRIPTS / "DoxygenNavigation.xml").read_text(encoding="utf-8")
    text = re.sub(r"<navindex>.*?</navindex>\n?", lambda _: navigation, layout.read_text(encoding="utf-8"), flags=re.DOTALL)
    layout.write_text(text, encoding="utf-8")
    return layout


def build_api() -> None:
    doxyfile = (SCRIPTS / "Doxyfile").read_text(encoding="utf-8")
    broken = find_broken_guide_links(input_directories(doxyfile))
    if broken:
        raise DocsError("Broken @guide links:\n" + "\n".join(broken))

    doxygen = find_doxygen()
    shutil.rmtree(API, ignore_errors=True)
    API.mkdir(parents=True)

    print("Generating the API reference", flush=True)
    doxyfile += f'\nOUTPUT_DIRECTORY = "{API.as_posix()}"\nLAYOUT_FILE = "{write_layout(doxygen).as_posix()}"\n'
    result = run([doxygen, "-"], input=doxyfile, text=True, encoding="utf-8", stderr=subprocess.PIPE)
    # Doxygen can't find the scope of specializations of a third-party template, which is not a mistake in the headers.
    warnings = [line.replace(ROOT.as_posix() + "/", "") for line in result.stderr.splitlines()
                if line.strip() and "scope for class eastl::hash<" not in line]
    (API / "warnings.txt").write_text("\n".join(warnings), encoding="utf-8")
    if warnings:
        print("\n".join(warnings))

    if result.returncode != 0:
        raise DocsError("doxygen failed")


def main() -> int:
    parser = argparse.ArgumentParser(prog="docs.bat", description=__doc__.splitlines()[0])
    parser.add_argument("command", nargs="?", choices=["serve", "build"], default="serve",
                        help="serve: build and serve with live reload of the guides (default); "
                             "build: write the static site to cmake-build/docs/site and fail on broken links")
    parser.add_argument("--host", default="127.0.0.1", help="address to serve on; 0.0.0.0 makes the site visible on the network")
    parser.add_argument("--port", type=int, default=8000)
    parser.add_argument("--skip-api", action="store_true", help="reuse the API reference of the previous run")
    arguments = parser.parse_args()

    try:
        os.environ["NO_MKDOCS_2_WARNING"] = "1"  # A banner of the Material theme about MkDocs 2, which requirements.txt excludes.
        python = find_python()
        if not arguments.skip_api or not (API / "xml/index.xml").is_file():
            build_api()

        if arguments.command == "build":
            return run([python, "-m", "mkdocs", "build", "--strict", "--quiet", "--site-dir", SITE]).returncode

        return run([python, "-m", "mkdocs", "serve", "--dev-addr", f"{arguments.host}:{arguments.port}"]).returncode
    except KeyboardInterrupt:
        return 0
    except (DocsError, OSError, subprocess.CalledProcessError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
