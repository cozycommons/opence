"""Portable file staging and SDL bootstrap for the Web Ninja graph."""

import argparse
from pathlib import Path
import shutil
import subprocess
import sys


def tool_command(tool):
    path = Path(tool)
    # SDK launchers on Windows are batch files; call their Python entry point
    # directly so paths and arguments need no second command-shell quoting.
    if path.suffix == ".bat" and path.with_suffix(".py").is_file():
        path = path.with_suffix(".py")
    return [sys.executable, str(path)] if path.suffix == ".py" else [str(path)]


def copy(source, destination):
    destination = Path(destination)
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, destination)


def sdl(emcc, port, stamp, license_path, tag):
    stamp = Path(stamp)
    stamp.parent.mkdir(parents=True, exist_ok=True)
    source, obj = Path(str(stamp) + ".c"), Path(str(stamp) + ".o")
    try:
        source.write_text("#include <SDL3/SDL.h>\n", encoding="ascii")
        subprocess.run([*tool_command(emcc), f"--use-port={port}", "-pthread", "-c", str(source),
                        "-o", str(obj)], check=True)
        config = Path(emcc).with_name("em-config" + Path(emcc).suffix)
        cache = subprocess.check_output([*tool_command(config), "CACHE"], text=True).strip()
        copy(Path(cache) / "ports" / "halo_sdl3" / f"SDL-{tag}" / "LICENSE.txt", license_path)
        stamp.touch()
    finally:
        source.unlink(missing_ok=True)
        obj.unlink(missing_ok=True)


def played_functions(text):
    """A profile's text (llvm-profdata merge --text) without the functions its training never ran.

    A profile says such a function is cold, and the compiler then neither inlines into it nor calls it as it would
    without a profile. The profiles are recorded in the campaign (tools/pgo_train.py), where a multiplayer game's
    rules never run, and the browser's games are multiplayer: a function with no record is compiled as it was."""
    played = []
    for record in text.split("\n\n"):
        # (a name, its hash, how many counters and the counters, between comments; the file's kind goes first)
        lines = [line for line in record.splitlines() if line and not line.startswith(("#", ":"))]
        if len(lines) >= 3 and not any(int(count) for count in lines[3:3 + int(lines[2])]):
            played += [line for line in record.splitlines() if line.startswith(":")]
            continue
        played.append(record)
    return "\n\n".join(played) + "\n"


def llvm_root(emcc):
    """The folder of Emscripten's own LLVM tools, by the em-config beside emcc."""
    config = Path(emcc).with_name("em-config" + Path(emcc).suffix)
    return subprocess.check_output([*tool_command(config), "LLVM_ROOT"], text=True).strip()


def profile(emcc, source, destination):
    tools = llvm_root(emcc)
    profdata = shutil.which("llvm-profdata", path=tools)
    if not profdata:
        raise FileNotFoundError(f"Emscripten's llvm-profdata is not in {tools}: configure.py --pgo=off builds without it")
    text = Path(str(destination) + ".txt")
    text.parent.mkdir(parents=True, exist_ok=True)
    try:
        subprocess.run([profdata, "merge", "--text", "-o", str(text), str(source)], check=True)
        text.write_text(played_functions(text.read_text(encoding="utf-8")), encoding="utf-8", newline="\n")
        subprocess.run([profdata, "merge", "-o", str(destination), str(text)], check=True)
    finally:
        text.unlink(missing_ok=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    stage = commands.add_parser("copy")
    stage.add_argument("source")
    stage.add_argument("destination")
    bootstrap = commands.add_parser("sdl")
    for name in ("emcc", "port", "stamp", "license", "tag"):
        bootstrap.add_argument("--" + name, required=True)
    optimise = commands.add_parser("profile")
    optimise.add_argument("--emcc", required=True)
    optimise.add_argument("source")
    optimise.add_argument("destination")
    args = parser.parse_args()
    if args.command == "copy":
        copy(args.source, args.destination)
    elif args.command == "profile":
        profile(args.emcc, args.source, args.destination)
    else:
        sdl(args.emcc, args.port, args.stamp, args.license, args.tag)


if __name__ == "__main__":
    main()
