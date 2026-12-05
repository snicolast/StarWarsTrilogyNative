"""Moves the game to another commit of NicoEngine, which its module for the engine is made with.

The commit is written in third_party/nicoengine.txt, with the URL of that
commit's archive and its SHA256 (docs/NICOENGINE.md). CMake downloads it
itself; build.bat and NicoLauncher do not, so that a download that fails
only leaves the module out.

    python tools/pin_engine.py <commit>     download that commit's archive and write it
    python tools/pin_engine.py --check      only check the line is whole (no download)

<commit>: the whole 40 characters, of a commit already on GitHub.
"""
import hashlib
import re
import sys
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PIN = ROOT / "third_party" / "nicoengine.txt"
REPO = "snicolast/NicoEngine"
LINE = re.compile(r"^NicoEngine[ \t]+(\S+)[ \t]+(\S+)[ \t]+([0-9a-f]{64})[ \t]*$", re.M)


def check():
    m = LINE.search(PIN.read_text(encoding="utf-8"))
    if not m:
        print("error: third_party/nicoengine.txt has no NicoEngine line")
        return 1
    file, url, sha = m.groups()
    commit = re.fullmatch(rf"https://github\.com/{REPO}/archive/([0-9a-f]{{40}})\.zip", url)
    if not commit or file != f"NicoEngine-{commit.group(1)}.zip":
        print("error: third_party/nicoengine.txt: the file and the URL are not of one commit's archive")
        return 1
    if sha == "0" * 64:
        print("error: NicoEngine's SHA256 is not filled in (python tools/pin_engine.py <commit>)")
        return 1
    print(f"NicoEngine: {url}")
    return 0


def pin(commit):
    if not re.fullmatch(r"[0-9a-f]{40}", commit):
        print("error: the commit's whole 40 characters, in lower case")
        return 1
    url = f"https://github.com/{REPO}/archive/{commit}.zip"
    with urllib.request.urlopen(url, timeout=120) as r:
        sha = hashlib.sha256(r.read()).hexdigest()
    text = PIN.read_text(encoding="utf-8")
    if not LINE.search(text):
        print("error: no NicoEngine line in third_party/nicoengine.txt")
        return 1
    PIN.write_text(LINE.sub(f"NicoEngine NicoEngine-{commit}.zip {url} {sha}", text), encoding="utf-8", newline="\n")
    print(f"NicoEngine at {commit} (SHA256 {sha}): third_party/nicoengine.txt written")
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print(__doc__)
        sys.exit(1)
    sys.exit(check() if sys.argv[1] == "--check" else pin(sys.argv[1]))
