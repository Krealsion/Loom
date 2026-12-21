# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (c) 2026 Joshua DeMoss
"""Weaves in three languages on one bus: a session host (`loom-host --serve`) with an Odin greeter
and a C++ greeter loaded, and a Python tool, run by the session's run manager, that asks each.

It makes a session folder, writes its boot plan (the run manager and the two greeters) and its
catalog (the `languages` tool package), starts the host and makes the weaver's decisions at its
console: each artifact may run, may answer in its own vocabulary, and a greeter may ask the other;
the run manager may pass on to a run the four rules the tool asks for. Then it runs
`languages/together` and prints what each greeter said. Exit 0 when the run passed, else 1.

    python3 demo.py --host <loom-host> --runs <loom-runs library> --runtime <lib/loom/python>
                    --odin-greeter <its library> --cpp-greeter <its library> --work <a folder>

The work folder holds the session, so it must be on a file system that keeps permissions
(NTFS, ext4), never FAT or exFAT. It is made again on every run; the host is stopped at the end.
"""

import argparse
import json
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))

RUN_MANAGER = [
    "authority trust runs --rebuilds",
    "authority allow runs loom.session.ExpectRun v1 -> role loom.session",
    "authority allow runs loom.session.ForgetRun v1 -> role loom.session",
    "authority allow runs loom.runs.Tools v1 -> any target",
    "authority allow runs loom.runs.ToolDescription v1 -> any target",
    "authority allow runs loom.runs.Run v2 -> any target",
    "authority allow runs loom.runs.RunList v2 -> any target",
    "authority allow runs loom.runs.Directive v1 -> any target",
    "authority allow runs loom.runs.ArtifactPage v1 -> any target",
]


def decisions(args):
    lines = list(RUN_MANAGER)
    # What the run manager may pass on to a run of the tool: exactly what the tool asks for.
    for role in ("odin.greeter", "cpp.greeter"):
        lines.append("authority allow runs Greet v1 -> role " + role)
        lines.append("authority allow runs Relay v1 -> role " + role)
    # Each greeter may run, answer, and ask the other for a Relay's sake.
    for name, other in (("odin-greeter", "cpp.greeter"), ("cpp-greeter", "odin.greeter")):
        lines.append("authority trust %s --rebuilds" % name)
        lines.append("authority allow %s Greeting v1 -> any target" % name)
        lines.append("authority allow %s Greet v1 -> role %s" % (name, other))
    lines.append("start runs %s loom.runs" % args.runs)
    lines.append("start odin-greeter %s odin.greeter" % args.odin_greeter)
    lines.append("start cpp-greeter %s cpp.greeter" % args.cpp_greeter)
    return lines


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    for name in ("host", "runs", "runtime", "odin-greeter", "cpp-greeter", "work"):
        ap.add_argument("--" + name, required=True)
    ap.add_argument("--timeout", type=float, default=60.0)
    args = ap.parse_args()
    for name in ("host", "runs", "runtime", "odin_greeter", "cpp_greeter", "work"):
        setattr(args, name, os.path.abspath(getattr(args, name)))
    sys.dont_write_bytecode = True
    sys.path.insert(0, args.runtime)
    from loom_session.session import Session, read_session_file

    shutil.rmtree(args.work, ignore_errors=True)
    session_dir = os.path.join(args.work, "session")
    os.makedirs(session_dir)
    with open(os.path.join(session_dir, "loom-boot.json"), "w", encoding="utf-8") as f:
        json.dump({"boot": [{"name": "runs", "path": args.runs, "role": "loom.runs"},
                            {"name": "odin-greeter", "path": args.odin_greeter,
                             "role": "odin.greeter"},
                            {"name": "cpp-greeter", "path": args.cpp_greeter,
                             "role": "cpp.greeter"}]}, f, indent=1)
    with open(os.path.join(session_dir, "loom-tools.json"), "w", encoding="utf-8") as f:
        json.dump({"python": sys.executable, "runtime": args.runtime,
                   "packages": [{"path": os.path.join(HERE, "tools", "languages"),
                                 "approve": "any-revision"}]}, f, indent=1)

    # The first boot is refused, each artifact with no decision yet; the decisions typed at the
    # console then start them. Closing the console leaves the host serving.
    log_path = os.path.join(args.work, "host.log")
    log = open(log_path, "wb")
    host = subprocess.Popen([args.host, "--serve", session_dir], stdin=subprocess.PIPE,
                            stdout=log, stderr=subprocess.STDOUT, cwd=session_dir)
    host.stdin.write(("\n".join(decisions(args)) + "\n").encode("utf-8"))
    host.stdin.close()
    try:
        deadline = time.monotonic() + args.timeout
        while True:
            try:
                if read_session_file(session_dir).get("pid") == host.pid:
                    with Session.attach(session_dir) as s:
                        if any(r["id"] == "languages/together" for r in s.tools()["rows"]):
                            break
            except Exception:
                pass
            if host.poll() is not None or time.monotonic() > deadline:
                print("the session host did not come up serving the tool; its log: " + log_path)
                return 1
            time.sleep(0.2)

        with Session.attach(session_dir) as s:
            s.start("languages/together", "together")
            run = s.wait("together", timeout=args.timeout)
            state = run["state"]
            print("languages/together: %s -- %s" % (state, run.get("summary", "")))
            out = os.path.join(run["directory"], "out", "together.txt")
            if os.path.exists(out):
                with open(out, "r", encoding="utf-8") as f:
                    print(f.read(), end="")
            if state != "passed":
                print("the run did not pass; its record: " + os.path.join(run["directory"], "run.json"))
                return 1
            s.shutdown("the demo is done")
        host.wait(timeout=args.timeout)
        return 0
    finally:
        if host.poll() is None:
            host.kill()
            host.wait()
        log.close()


if __name__ == "__main__":
    sys.exit(main())
