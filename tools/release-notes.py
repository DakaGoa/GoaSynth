#!/usr/bin/env python3
"""Release notes from CHANGELOG.md, for the GitHub release and the legacy update feed.

    python tools/release-notes.py --body 1.7.0
        print the markdown body for the GitHub release of that version

    python tools/release-notes.py --check
        exit 1 unless CHANGELOG.md has a released section for the project version

    python tools/release-notes.py --feed docs/version.json --installer-size "21.8 MB"
        rewrite the legacy update feed for the newest released version

The website (https://github.com/DakaGoa/dakagoa.com) has its own, richer copy
of the changelog handling: it reads this repository's CHANGELOG.md at each
release tag and builds the site's release notes and its feed from that. The
feed written here only serves GoaSynth 1.7.0 and older, which read
https://dakagoa.github.io/GoaSynth/version.json; newer builds read the site.

Plain Python 3, no third-party modules.
"""

import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CHANGELOG = ROOT / "CHANGELOG.md"
SITE_URL = "https://dakagoa.com/goasynth/"

MONTHS = ["", "January", "February", "March", "April", "May", "June", "July",
          "August", "September", "October", "November", "December"]
HEADING = re.compile(r"^## \[(.+?)\](?: - (\d{4}-\d{2}-\d{2}))?\s*$")
CATEGORY = re.compile(r"^### (.+?)\s*$")


def die(message: str) -> None:
    print("release-notes: " + message, file=sys.stderr)
    sys.exit(1)


def parse_changelog(text: str) -> list[dict]:
    """Versions in file order (newest first): {"tag", "date", "lede", "notes": [(category, bullet)]}."""
    versions: list[dict] = []
    current: dict | None = None
    pending_category = ""
    for raw in text.splitlines():
        line = raw.rstrip()
        heading = HEADING.match(line)
        if heading:
            current = {"tag": heading.group(1), "date": heading.group(2) or "", "lede": "", "notes": []}
            versions.append(current)
            pending_category = ""
            continue
        if current is None:
            continue
        if line.startswith("## "):
            current = None
            continue
        category = CATEGORY.match(line)
        if category:
            pending_category = category.group(1)
            continue
        if line.startswith("- "):
            if pending_category:
                current["notes"].append((pending_category, line[2:].strip()))
            continue
        if line.strip() and not pending_category and not line.startswith(("###", "##")):
            current["lede"] = (current["lede"] + " " + line.strip()).strip()
    return versions


def pretty_date(iso: str) -> str:
    if not iso:
        return ""
    y, m, d = (int(p) for p in iso.split("-"))
    return f"{d} {MONTHS[m]} {y}"


def plain(text: str) -> str:
    return re.sub(r"`([^`]+)`", r"\1", re.sub(r"\*\*(.+?)\*\*", r"\1", text))


def released(versions: list[dict]) -> list[dict]:
    return [v for v in versions if v["tag"] != "Unreleased"]


def body(versions: list[dict], tag: str) -> str:
    for v in versions:
        if v["tag"] == tag:
            lines = [f"## GoaSynth {v['tag']}" + (f" — {pretty_date(v['date'])}" if v["date"] else ""), ""]
            if v["lede"]:
                lines += [v["lede"], ""]
            lines += [f"- **{category}.** {bullet}" for category, bullet in v["notes"]]
            return "\n".join(lines)
    die(f"no version {tag} in CHANGELOG.md")
    return ""


def project_version() -> str:
    found = re.search(r"project\(\s*GoaSynth\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)",
                      (ROOT / "CMakeLists.txt").read_text(encoding="utf-8"))
    if not found:
        die("could not read the version from project() in CMakeLists.txt")
    return found.group(1)


def main() -> int:
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--body", metavar="X.Y.Z", help="print the GitHub release body for a version")
    parser.add_argument("--check", action="store_true", help="CHANGELOG.md must have the project version, released")
    parser.add_argument("--feed", metavar="FILE", help="rewrite this update feed for the newest release")
    parser.add_argument("--installer-size", default="", help='e.g. "21.8 MB", shown by the update dialog')
    args = parser.parse_args()

    versions = parse_changelog(CHANGELOG.read_text(encoding="utf-8"))
    rel = released(versions)
    if not rel:
        die("CHANGELOG.md has no released version")

    if args.body:
        print(body(versions, args.body))
        return 0

    if args.check:
        version = project_version()
        if rel[0]["tag"] != version:
            die(f"CMakeLists.txt is {version} but the newest released CHANGELOG.md section is {rel[0]['tag']}")
        print(f"release-notes: CHANGELOG.md and CMakeLists.txt agree on {version}")
        return 0

    if args.feed:
        newest = rel[0]
        feed = {"latest": newest["tag"], "url": SITE_URL,
                "notes": [plain(bullet) for _cat, bullet in newest["notes"]]}
        if newest["date"]:
            feed["released"] = pretty_date(newest["date"])
        if args.installer_size:
            feed["installer_size"] = args.installer_size
        Path(args.feed).write_text(json.dumps(feed, indent=2, ensure_ascii=False) + "\n",
                                   encoding="utf-8", newline="\n")
        print(f"release-notes: {args.feed} now says {newest['tag']}")
        return 0

    parser.print_help()
    return 1


if __name__ == "__main__":
    sys.exit(main())
