#!/usr/bin/env python3
"""Generate CHANGELOG.md from git history, and make releases.

Works the same on Linux, macOS and Windows; needs only Python 3.9+ and git.

  python3 scripts/release.py changelog        Rewrite CHANGELOG.md
  python3 scripts/release.py release          Release the current version
  python3 scripts/release.py release patch    Bump, then release
                                              (patch, minor, major or x.y.z)

A release updates CMakeLists.txt and CHANGELOG.md, commits them and creates the
tag vX.Y.Z. It never pushes.
"""

import argparse
import datetime
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CMAKE_FILE = ROOT / "CMakeLists.txt"
CHANGELOG_FILE = ROOT / "CHANGELOG.md"

# Windows and macOS version fields only take numbers, so no "-beta" suffixes.
VERSION_RE = re.compile(r"\d+\.\d+\.\d+")
PROJECT_RE = re.compile(r"(project\(my_render VERSION )(\d+\.\d+\.\d+)")
COMMIT_RE = re.compile(r"(\w+)(?:\([^)]*\))?(!)?\s*:\s*(.+)")

# Commit type -> changelog heading. Types in SKIPPED are left out, and commits
# without a known type go under "Other".
HEADINGS = {
    "feat": "Added",
    "impr": "Improved",
    "perf": "Improved",
    "fix": "Fixed",
}
SKIPPED = {"refactor", "chore", "tool", "docs", "test", "build", "ci", "style"}
SECTION_ORDER = ["Breaking changes", "Added", "Improved", "Fixed", "Other"]


def git(*args):
    result = subprocess.run(
        ["git", *args], cwd=ROOT, capture_output=True, encoding="utf-8"
    )
    if result.returncode != 0:
        sys.exit(f"git {args[0]} failed: {result.stderr.strip()}")
    return result.stdout.strip()


def write(path, text):
    # Always LF, so that a release made on Windows gives the same files.
    with open(path, "w", encoding="utf-8", newline="\n") as file:
        file.write(text)


def current_version():
    match = PROJECT_RE.search(CMAKE_FILE.read_text(encoding="utf-8"))
    if not match:
        sys.exit("No project(my_render VERSION x.y.z) in CMakeLists.txt")
    return match.group(2)


def as_tuple(version):
    return tuple(int(part) for part in version.split("."))


def bumped(version, bump):
    major, minor, patch = as_tuple(version)
    if bump == "major":
        return f"{major + 1}.0.0"
    if bump == "minor":
        return f"{major}.{minor + 1}.0"
    if bump == "patch":
        return f"{major}.{minor}.{patch + 1}"
    if not VERSION_RE.fullmatch(bump):
        sys.exit(f"'{bump}' is not patch, minor, major or x.y.z")
    if as_tuple(bump) <= as_tuple(version):
        sys.exit(f"{bump} is not newer than {version}")
    return bump


def release_tags():
    """Version tags reachable from HEAD, oldest first."""
    tags = [
        tag
        for tag in git("tag", "--merged", "HEAD", "--list", "v*").splitlines()
        if VERSION_RE.fullmatch(tag[1:])
    ]
    return sorted(tags, key=lambda tag: as_tuple(tag[1:]))


def section(title, revisions):
    groups = {}
    log = git("log", "--no-merges", "--format=%h%x09%s", revisions)
    for line in log.splitlines():
        commit, subject = line.split("\t", 1)
        match = COMMIT_RE.fullmatch(subject)
        kind = match.group(1).lower() if match else ""
        if match and match.group(2):
            heading, text = "Breaking changes", match.group(3)
        elif kind in SKIPPED or "readme" in subject.lower():
            continue
        elif kind in HEADINGS:
            heading, text = HEADINGS[kind], match.group(3)
        else:
            heading, text = "Other", subject
        text = text[0].upper() + text[1:]
        groups.setdefault(heading, []).append(f"- {text} ({commit})")

    lines = [f"## {title}", ""]
    for heading in SECTION_ORDER:
        if heading in groups:
            lines += [f"### {heading}", "", *groups[heading], ""]
    if not groups:
        lines += ["No notable changes.", ""]
    return "\n".join(lines)


def write_changelog(version):
    sections = []
    previous = None
    for tag in release_tags():
        date = git("log", "-1", "--format=%cs", tag)
        revisions = f"{previous}..{tag}" if previous else tag
        sections.append(section(f"{tag} ({date})", revisions))
        previous = tag

    # Commits after the last tag belong to `version`, unless that is released.
    revisions = f"{previous}..HEAD" if previous else "HEAD"
    if previous != f"v{version}":
        date = datetime.date.today().isoformat()
        sections.append(section(f"v{version} ({date})", revisions))
    elif git("rev-list", revisions):
        sections.append(section("Unreleased", revisions))

    intro = (
        "# Changelog\n\n"
        "Generated from the commit messages by `scripts/release.py`. "
        "Edits made by hand are overwritten.\n\n"
    )
    text = intro + "\n".join(reversed(sections))
    write(CHANGELOG_FILE, text.rstrip() + "\n")


def release(bump):
    if git("status", "--porcelain", "--untracked-files=no"):
        sys.exit("Commit or stash your changes first")

    version = current_version()
    if bump:
        version = bumped(version, bump)
    if git("tag", "--list", f"v{version}"):
        sys.exit(f"v{version} is already released; pass patch, minor or major")

    cmake = CMAKE_FILE.read_text(encoding="utf-8")
    write(CMAKE_FILE, PROJECT_RE.sub(rf"\g<1>{version}", cmake, count=1))
    write_changelog(version)

    git("add", "CMakeLists.txt", "CHANGELOG.md")
    if git("diff", "--cached", "--name-only"):
        git("commit", "-m", f"chore: Release v{version}")
    git("tag", "-a", f"v{version}", "-m", f"PolyWater v{version}")
    print(f"Released v{version}. To publish it:")
    print(f"  git push origin HEAD v{version}")


def main():
    parser = argparse.ArgumentParser(description="PolyWater releases")
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("changelog", help="rewrite CHANGELOG.md")
    release_parser = commands.add_parser("release", help="commit and tag")
    release_parser.add_argument(
        "bump", nargs="?", help="patch, minor, major or x.y.z"
    )
    args = parser.parse_args()

    if args.command == "changelog":
        write_changelog(current_version())
    else:
        release(args.bump)


if __name__ == "__main__":
    main()
