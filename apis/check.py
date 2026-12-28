"""Builds and runs every port it finds a compiler for, and compares each one's
conformance report with the Python one, section by section.

    python check.py
    python check.py --all         a port whose compiler is not found is a failure
    python check.py --complete    a section a port does not print is a failure too
    python check.py --root <dir>  report on another folder holding genes/, breeds/, names/
                                  and apis/test-horses.json
    python check.py --only rust   one port (java, rust, cpp, c)

It also checks the Python reader's colour names against the names expected in
test-horses.json. Build output goes to a temporary folder. For MSVC, run this from a
Developer Command Prompt.
Exit 0 if every port that ran matched in every section it printed.
"""

import json
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)


def run(cmd, cwd):
    return subprocess.run(cmd, cwd=cwd, capture_output=True)


def exe(path):
    return path + (".exe" if os.name == "nt" else "")


def java(tmp):
    if not (shutil.which("javac") and shutil.which("java")):
        return None
    d = os.path.join(HERE, "java")
    built = run(["javac", "-d", tmp, "OpenEquineGenetics.java", "Conformance.java"], d)
    if built.returncode:
        return built
    return run(["java", "-cp", tmp, "Conformance", ROOT], d)


def rust(tmp):
    if not shutil.which("cargo"):
        return None
    env = dict(os.environ)
    env.setdefault("CARGO_TARGET_DIR", os.path.join(tmp, "target"))
    return subprocess.run(["cargo", "run", "--quiet", "--example", "conformance", "--", ROOT],
                          cwd=os.path.join(HERE, "rust"), capture_output=True, env=env)


def native(tmp, folder, sources, gnu, msvc_flags):
    d = os.path.join(HERE, folder)
    out = exe(os.path.join(tmp, "conformance"))
    for compiler in gnu:
        if shutil.which(compiler[0]):
            built = run(compiler + sources + ["-o", out] + (["-lm"] if folder == "c" else []), d)
            break
    else:
        if not shutil.which("cl"):
            return None
        built = run(["cl", "/nologo"] + msvc_flags + sources + ["/Fe" + out, "/Fo" + tmp + os.sep], d)
    if built.returncode:
        return built
    return run([out, ROOT], d)


PORTS = {
    "java": java,
    "rust": rust,
    "cpp": lambda tmp: native(tmp, "cpp", ["conformance.cpp"],
                              [["g++", "-std=c++17", "-O2"], ["clang++", "-std=c++17", "-O2"]],
                              ["/std:c++17", "/EHsc", "/O2"]),
    "c": lambda tmp: native(tmp, "c", ["conformance.c", "open_equine_genetics.c"],
                            [["gcc", "-std=c99", "-O2"], ["clang", "-std=c99", "-O2"]],
                            ["/O2"]),
}


def sections(report):
    """The report as {section name: its lines}, in order."""
    out = {}
    name = None
    for line in report.decode("utf-8", errors="replace").split("\n"):
        if line.startswith("== "):
            name = line[3:]
            out[name] = []
        elif name is not None:
            out[name].append(line)
    return out


def check_names(expected):
    """The Python reader's colour names against test-horses.json. Returns the number wrong."""
    path = os.path.join(ROOT, "apis", "test-horses.json")
    if not os.path.isfile(path) or "horses" not in expected:
        return 0
    with open(path, encoding="utf-8") as f:
        want = {h["id"]: h["name"] for h in json.load(f).get("horses", []) if "name" in h}
    wrong, horse, seen = 0, None, 0
    for line in expected["horses"]:
        if line.startswith("horse "):
            horse = line.split(" ")[1]
        elif line.startswith("  name ") and horse in want:
            seen += 1
            if line[7:] != want[horse]:
                wrong += 1
                print(f"names  {horse}: expected \"{want[horse]}\", the Python reader gives \"{line[7:]}\"")
    if want:
        print(f"names  {seen - wrong} of {len(want)} expected colour names are what the Python reader gives")
    return wrong + (len(want) - seen)


def main():
    global ROOT
    args = sys.argv[1:]
    if "--root" in args:
        ROOT = os.path.abspath(args[args.index("--root") + 1])
    only = args[args.index("--only") + 1] if "--only" in args else None
    reference = run([sys.executable, "conformance.py", ROOT], os.path.join(HERE, "python"))
    if reference.returncode:
        print("python FAILED:\n" + (reference.stdout + reference.stderr).decode(errors="replace"))
        sys.exit(1)
    expected = sections(reference.stdout)
    failed = check_names(expected) > 0
    require_all = "--all" in args
    complete = "--complete" in args
    for name, port in PORTS.items():
        if only and name != only:
            continue
        with tempfile.TemporaryDirectory() as tmp:
            result = port(tmp)
        if result is None:
            failed = failed or require_all
            print(f"{name:5} skipped: no compiler found")
            continue
        if result.returncode:
            failed = True
            print(f"{name:5} FAILED to build or run:\n{(result.stdout + result.stderr).decode(errors='replace')}")
            continue
        got = sections(result.stdout)
        differs = False
        for section, want in expected.items():
            if section not in got:
                continue
            have = got[section]
            if have != want:
                differs = True
                line = next((i for i, (a, b) in enumerate(zip(have, want)) if a != b), min(len(have), len(want)))
                print(f"{name:5} DIFFERS from python in section {section}, line {line + 1}:"
                      f"\n  python: {want[line] if line < len(want) else '(end)'}"
                      f"\n  {name}: {have[line] if line < len(have) else '(end)'}")
        extra = [s for s in got if s not in expected]
        missing = [s for s in expected if s not in got]
        if extra:
            differs = True
            print(f"{name:5} prints a section python does not: {', '.join(extra)}")
        if not got:
            differs = True
            print(f"{name:5} printed no section at all")
        failed = failed or differs or (complete and bool(missing))
        if not differs:
            matched = [s for s in expected if s in got]
            lines = sum(len(expected[s]) for s in matched)
            print(f"{name:5} matches python in {len(matched)} of {len(expected)} sections ({lines} lines)"
                  + (f"; missing: {', '.join(missing)}" if missing else ""))
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
