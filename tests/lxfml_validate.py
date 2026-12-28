#!/usr/bin/env python3
"""Checks LXFML files against the schemas in src/lego/lxfml/schema.

Usage: lxfml_validate.py [--errors N] FOLDER_OR_FILE...

Takes every .lxfml file below the folders, picks the schema by the version in the file and runs
xmllint (libxml2) on it. Prints the counts per version and the first N errors of each version
(default 5). Exit code 1 if a file is not valid, 2 if nothing could be checked.
"""
import argparse
import collections
import pathlib
import re
import shutil
import subprocess
import sys

SCHEMAS = pathlib.Path(__file__).resolve().parent.parent / "src/lego/lxfml/schema"
ATTR = r'\s%s\s*=\s*["\'](\d+)["\']'


def version(path):
    """(major, minor) from the root element, or None."""
    head = path.read_bytes()[:4096].decode("utf-8", "replace")
    root = re.search(r"<LXFML\b[^>]*>", head)
    if not root:
        return None
    for major, minor in (("versionMajor", "versionMinor"), ("majorVersion", "minorVersion")):
        a, b = (re.search(ATTR % n, root[0]) for n in (major, minor))
        if a and b:
            return int(a[1]), int(b[1])
    return None


def schemas():
    """[(first version, last version, path)] from the names: lxfml-5.4-5.14.xsd, lxfml-7.0.xsd."""
    out = []
    for p in SCHEMAS.glob("lxfml-*.xsd"):
        ends = [tuple(map(int, v.split("."))) for v in p.stem.removeprefix("lxfml-").split("-")]
        out.append((ends[0], ends[-1], p))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("paths", nargs="+", type=pathlib.Path)
    ap.add_argument("--errors", type=int, default=5, help="errors to print per version")
    args = ap.parse_args()
    if not shutil.which("xmllint"):
        sys.exit("xmllint not found (package libxml2 or libxml2-utils)")

    files = collections.defaultdict(list)
    for p in args.paths:
        found = [p] if p.is_file() else sorted(q for q in p.rglob("*") if q.suffix.lower() == ".lxfml" and q.is_file())
        for q in found:
            files[version(q)].append(q)
    if not files:
        print("no .lxfml files found")
        return 2

    known = schemas()
    failed = 0
    for v in sorted(files, key=lambda v: v or (0, 0)):
        label = "%d.%d" % v if v else "no version"
        xsd = next((x for lo, hi, x in known if v and lo <= v <= hi), None)
        if not xsd:
            print(f"{label}: {len(files[v])} files, no schema")
            failed += len(files[v])
            continue
        valid, errors = 0, []
        for i in range(0, len(files[v]), 50):
            batch = [str(q) for q in files[v][i:i + 50]]
            r = subprocess.run(["xmllint", "--noout", "--huge", "--schema", str(xsd), *batch],
                               stderr=subprocess.PIPE, text=True, errors="replace")
            lines = r.stderr.splitlines()
            valid += sum(1 for line in lines if line.endswith(" validates"))
            errors += [line for line in lines if "error" in line]
        bad = len(files[v]) - valid
        failed += bad
        print(f"{label}: {valid} of {len(files[v])} valid ({xsd.name})")
        for line in errors[:args.errors]:
            print("   " + line[:400])
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
