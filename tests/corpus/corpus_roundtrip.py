#!/usr/bin/env python3
"""Corpus round trip: every distinct file of the LU client history database through
roundtrip_sweep --list (parse -> write -> byte compare).

    corpus_roundtrip.py --db history.sqlite --sweep build/tests/roundtrip_sweep \
        [--ext .nif,.kf] [--limit N] [--out report.json]

The database (built by the lu-client-history project) has one row per distinct file
content in `blobs` (md5, abs_path: a readable copy on disk) and every place that content
was seen in `blob_sources` (path inside a client). A file is checked once, as the format
of the extension most of its paths carry. A file that crashes the sweep is reported as
CRASH and the run resumes after it.

The report gives, per extension, the count of each status (OK, PARSE, DIFF, SKIP, QUIRK,
NOFORMAT, CRASH, MISSING) and every file that did not come out OK.
"""
import argparse
import collections
import json
import os
import sqlite3
import subprocess
import sys
import tempfile


def blob_exts(db):
    """md5 -> (ext, abs_path, n_paths); ext is the commonest lower-case extension."""
    con = sqlite3.connect(f"file:{db}?mode=ro", uri=True)
    abs_paths = dict(con.execute("select md5, abs_path from blobs"))
    votes = collections.defaultdict(collections.Counter)
    for md5, path in con.execute("select md5, path from blob_sources"):
        name = path.replace("\\", "/").rsplit("/", 1)[-1]
        ext = "." + name.rsplit(".", 1)[1].lower() if "." in name else ""
        if ext == ".dat" and name.lower().startswith("ndaudio"):
            ext = ".ndaudio"  # NDAudioMixer.dat / NDAudioMetaEvents.dat
        votes[md5][ext] += 1
    out = {}
    for md5, c in votes.items():
        ext = c.most_common(1)[0][0]
        out[md5] = (ext, abs_paths.get(md5), sum(c.values()))
    return out


def run_sweep(sweep, items, timeout):
    """items: [(ext, path)]. Returns {path: (status, detail)}."""
    results = {}
    todo = list(items)
    while todo:
        with tempfile.NamedTemporaryFile("w", suffix=".lst", delete=False) as f:
            for ext, path in todo:
                f.write(f"{ext}\t{path}\n")
            lst = f.name
        try:
            proc = subprocess.run([sweep, "--list", lst], capture_output=True, text=True,
                                  errors="replace", timeout=timeout)
            out, crashed = proc.stdout, proc.returncode != 0
        except subprocess.TimeoutExpired as e:
            out = (e.stdout or b"").decode("utf-8", "replace") if isinstance(e.stdout, bytes) else (e.stdout or "")
            crashed = True
        finally:
            os.unlink(lst)
        done = 0
        for line in out.splitlines():
            parts = line.split("\t", 3)
            if len(parts) < 4:
                continue
            results[parts[2]] = (parts[0], parts[3])
            done += 1
        if not crashed or done >= len(todo):
            # Lines lost without a crash would be a bug in the sweep; count them.
            for ext, path in todo[done:]:
                results.setdefault(path, ("CRASH", "no result line"))
            break
        ext, path = todo[done]
        results[path] = ("CRASH", "the sweep died on this file (signal or timeout)")
        todo = todo[done + 1:]
    return results


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--db", required=True, help="history.sqlite with the tables of all client versions")
    ap.add_argument("--sweep", required=True)
    ap.add_argument("--ext", help="comma-separated extensions to check (default: all)")
    ap.add_argument("--limit", type=int, help="at most N files per extension")
    ap.add_argument("--timeout", type=int, default=3600, help="seconds per sweep process")
    ap.add_argument("--out", help="write the JSON report here")
    args = ap.parse_args()

    blobs = blob_exts(args.db)
    by_ext = collections.defaultdict(list)
    for md5, (ext, path, n) in blobs.items():
        by_ext[ext].append((md5, path))
    wanted = set(args.ext.split(",")) if args.ext else None

    report = {"counts": {}, "files": {}}
    for ext in sorted(by_ext, key=lambda e: -len(by_ext[e])):
        if wanted and ext not in wanted:
            continue
        rows = sorted(by_ext[ext])
        if args.limit:
            rows = rows[: args.limit]
        items, missing = [], []
        for md5, path in rows:
            (items if path and os.path.isfile(path) else missing).append((md5, path))
        res = run_sweep(args.sweep, [(ext, p) for _, p in items], args.timeout) if items else {}
        counts = collections.Counter()
        bad = []
        for md5, path in items:
            status, detail = res.get(path, ("CRASH", "no result"))
            counts[status] += 1
            if status != "OK":
                bad.append([status, md5, path, detail])
        for md5, path in missing:
            counts["MISSING"] += 1
            bad.append(["MISSING", md5, path, ""])
        report["counts"][ext or "(none)"] = dict(counts)
        if bad:
            report["files"][ext or "(none)"] = bad
        line = " ".join(f"{k}={v}" for k, v in sorted(counts.items()))
        print(f"{ext or '(none)':12} {len(rows):7}  {line}", flush=True)

    if args.out:
        with open(args.out, "w") as f:
            json.dump(report, f, indent=1)
    return 0


if __name__ == "__main__":
    sys.exit(main())
