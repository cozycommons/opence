#!/usr/bin/env python3
"""Record the profile of a profile-guided native build (configure.py --pgo=train).

Runs an instrumented build (built with -fprofile-generate), Linux or
Windows, through the main menu and the opening minute of every campaign
level in the game data (level loading, cutscenes, the first gameplay with
AI), each a separate run that quits by itself (HALO_EXIT_AFTER), and merges
what they recorded into the profile the optimised build uses, one of the
profiles kept in pgo/.

Nobody plays, so what the profile learns is the engine's steady work
(rendering, AI, physics, sound), which is what matters for frame rates. The
multiplayer maps are left out: loaded this way they start no game, so nobody
spawns and the camera looks at the sky.

With --matches it plays those instead: a local Slayer game with bots on each
of the maps, three minutes each, hidden and at 60 frames a second (as a
browser draws, so that the ticks weigh what they do there). --with adds a
profile already recorded, the campaign's: what neither ran stays unoptimised
in the web build. A match counts only if its bots killed one another (its log
says so): one that only stood in a menu would teach the build the menu.

The runs use the game data in assets/ (read only: a scratch data root in the
work directory links to it and has its own init.txt, and saves go there
too), need a display, play silently and take about fifteen minutes. On
Windows, started from a session without a desktop (over ssh), each run is a
scheduled task in the session of the logged-in user.

Usage: pgo_train.py --binary build/linux/pgo-generate/opence --work build/pgo/linux
                    --output pgo/halo_linux.profdata
       pgo_train.py --matches --with pgo/halo_linux.profdata
                    --binary build/windows/pgo-generate/opence.exe --work build/pgo/matches
                    --output build/pgo/halo_matches.profdata

The profile holds the names of the game's functions and how often each ran,
nothing of the game data.
"""

import argparse
import glob
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path
from typing import Dict, List, NamedTuple, Optional

# seconds in the main menu, and in each level
MENU_SECONDS = 20
LEVEL_SECONDS = 60
# the campaign's levels: a10 to d40
CAMPAIGN_LEVEL = re.compile(r"[a-d][0-9]{2}")

# the multiplayer maps a match is played on, those of them there are: open and closed, with vehicles and without
MATCH_MAPS = ("bloodgulch", "sidewinder", "hangemhigh", "damnation", "chillout", "ratrace")
MATCH_SECONDS = 180
MATCH_BOTS = 8
# the frames a second a match is drawn at
MATCH_FRAMES = 60
# a second of the game's log (port/linux/game/network_test.c): each player's kills
MATCH_KILLS = re.compile(r"player (\d+): [^|]*? s-?\d+ k(-?\d+) d-?\d+")

# seconds a run may take beyond its own time to load and quit
MARGIN = 90


class Scene(NamedTuple):
    """a run of the game: its name, its seconds, its init.txt, more settings, and whether it is a match of bots"""
    name: str
    seconds: int
    init: Optional[str] = None
    settings: Dict[str, str] = {}
    match: bool = False


WINDOWS = os.name == "nt"
TASK_NAME = "HaloProfileTraining"


def remove_data_root(root: Path) -> None:
    """removes the scratch data root without following its links into the
    game data"""
    if not root.exists():
        return
    for entry in root.iterdir():
        if entry.is_symlink() or (WINDOWS and entry.is_dir() and os.path.isjunction(entry)):
            if WINDOWS and entry.is_dir():
                os.rmdir(entry)
            else:
                entry.unlink()
    shutil.rmtree(root)


def data_root(assets: Path, root: Path) -> None:
    """a data root linking to the game data in assets/, but not to the text
    files there (init.txt, and the logs the game writes: debug.txt ...).
    Windows links directories as junctions, which need no privileges, and
    copies files."""
    remove_data_root(root)
    root.mkdir(parents=True)
    for entry in assets.iterdir():
        if entry.suffix.lower() == ".txt":
            continue
        target = root / entry.name
        if not WINDOWS:
            target.symlink_to(entry.resolve())
        elif entry.is_dir():
            subprocess.run(["cmd", "/c", "mklink", "/J", str(target), str(entry.resolve())],
                           check=True, stdout=subprocess.DEVNULL)
        else:
            shutil.copy2(entry, target)


def without_desktop() -> bool:
    """whether this process runs in Windows' session 0, which has no desktop
    and no OpenGL driver (a service, or ssh)"""
    if not WINDOWS:
        return False
    import ctypes

    session = ctypes.c_ulong()
    if not ctypes.windll.kernel32.ProcessIdToSessionId(os.getpid(), ctypes.byref(session)):
        return False
    return session.value == 0


def run_directly(binary: Path, settings: Dict[str, str], timeout: int, log: Path) -> int:
    """runs the game, what it says in log"""
    try:
        with open(log, "wb") as output:
            return subprocess.run([str(binary.resolve())], env=dict(os.environ, **settings), stdout=output,
                                  stderr=subprocess.STDOUT, timeout=timeout).returncode
    except subprocess.TimeoutExpired:
        return -1


def run_on_desktop(binary: Path, settings: Dict[str, str], timeout: int, work: Path, log: Path) -> int:
    """runs the game in the session of the user logged in at the computer,
    through a scheduled task, and waits for it to finish; what it says in log"""
    script = work / "run.cmd"
    done = work / "run.done"
    lines = ["@echo off", f'cd /d "{Path.cwd()}"']
    # batch files expand %...%: the profile file name's %p must stay
    lines += [f'set "{name}={value.replace("%", "%%")}"' for name, value in settings.items()]
    # (the redirection goes first: "echo 0>file" would redirect handle 0)
    lines += [f'"{binary.resolve()}" > "{log.resolve()}" 2>&1', f'>"{done.resolve()}" echo %ERRORLEVEL%']
    script.write_text("\r\n".join(lines) + "\r\n", encoding="ascii")
    if done.exists():
        done.unlink()
    subprocess.run(["schtasks", "/create", "/tn", TASK_NAME, "/tr", str(script.resolve()), "/sc", "once",
                    "/st", "23:59", "/it", "/f"], check=True, stdout=subprocess.DEVNULL)
    try:
        subprocess.run(["schtasks", "/run", "/tn", TASK_NAME], check=True, stdout=subprocess.DEVNULL)
        deadline = time.monotonic() + timeout
        while not done.exists():
            if time.monotonic() > deadline:
                subprocess.run(["schtasks", "/end", "/tn", TASK_NAME], stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL)
                return -1
            time.sleep(1)
        time.sleep(1)
        text = done.read_text(encoding="ascii", errors="replace").strip()
        return int(text) if text.lstrip("-").isdigit() else -1
    finally:
        subprocess.run(["schtasks", "/delete", "/tn", TASK_NAME, "/f"], stdout=subprocess.DEVNULL,
                       stderr=subprocess.DEVNULL)


def scenes(assets: Path, matches: bool, maps: List[str], seconds: int, bots: int) -> List[Scene]:
    """what is played: the menu and the campaign's levels, or the matches"""
    installed = {path.stem.lower() for path in (assets / "maps").glob("*.map")}
    if not matches:
        levels = sorted(name for name in installed if CAMPAIGN_LEVEL.fullmatch(name))
        if not levels:
            sys.exit(f"pgo: no campaign levels in {assets / 'maps'}")
        return [Scene("menu", MENU_SECONDS)] + [
            Scene(level, LEVEL_SECONDS, f"map_name levels\\{level}\\{level}\n") for level in levels]
    missing = sorted(set(maps) - installed)
    if missing:
        sys.exit(f"pgo: not in {assets / 'maps'}: {', '.join(missing)}")
    maps = maps or [name for name in MATCH_MAPS if name in installed]
    if not maps:
        sys.exit(f"pgo: none of {', '.join(MATCH_MAPS)} in {assets / 'maps'}: name some with --maps")
    # (a score no match gets to: it ends by the clock)
    return [Scene(f"match-{name}", seconds, None, {
        "HALO_NETWORK_TEST": f"local:{name}:slayer", "HALO_NETWORK_TEST_START": "5", "HALO_NETWORK_TEST_SCORE": "500",
        "HALO_NETWORK_TEST_LOG": "1", "HALO_TEST_INPUT": "bot:1", "HALO_BOTS": str(bots), "HALO_HIDDEN_WINDOW": "1",
        "HALO_MAX_FPS": str(MATCH_FRAMES), "HALO_UPDATE_AUTO": "false"}, True) for name in maps]


def match_kills(log: str) -> int:
    """the kills of a match's players at its end, by the game's log"""
    kills: Dict[str, int] = {}
    for line in log.splitlines():
        if "network test: tick" in line:
            kills.update({player: int(count) for player, count in MATCH_KILLS.findall(line)})
    return sum(kills.values())


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--binary", type=Path, required=True)
    parser.add_argument("--work", type=Path, required=True, help="scratch directory for the runs")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--assets", type=Path, default=Path("assets"))
    parser.add_argument("--llvm-profdata", default=shutil.which("llvm-profdata") or "llvm-profdata")
    parser.add_argument("--with", dest="others", type=Path, action="append", default=[], metavar="PROFILE",
                        help="a profile already recorded, merged with what these runs record")
    parser.add_argument("--matches", action="store_true", help="play matches of bots, not the campaign")
    parser.add_argument("--maps", nargs="+", default=[], type=str.lower,
                        help=f"the matches' maps (default: those there are of {', '.join(MATCH_MAPS)})")
    parser.add_argument("--match-seconds", type=int, default=MATCH_SECONDS)
    parser.add_argument("--bots", type=int, default=MATCH_BOTS, choices=range(2, 16), metavar="2-15")
    args = parser.parse_args()
    if args.maps and not args.matches:
        parser.error("--maps names the matches' maps: it needs --matches")
    for profile in args.others:
        if not profile.is_file():
            sys.exit(f"pgo: no profile {profile}")

    if not (args.assets / "maps").is_dir():
        sys.exit(f"profile training needs the game data: {args.assets / 'maps'} not found (see README.md)")
    if not WINDOWS and not os.environ.get("WAYLAND_DISPLAY") and not os.environ.get("DISPLAY"):
        sys.exit("profile training runs the game and needs a display")
    use_task = without_desktop()
    if use_task:
        print("pgo: no desktop here: the runs are scheduled tasks on the logged-in user's desktop", flush=True)

    played = scenes(args.assets, args.matches, args.maps, args.match_seconds, args.bots)
    work = args.work
    raw = work / "raw"
    root = work / "data"
    saves = work / "save"
    if raw.exists():
        shutil.rmtree(raw)
    raw.mkdir(parents=True)
    saves.mkdir(parents=True, exist_ok=True)
    data_root(args.assets, root)

    for scene in played:
        name, seconds = scene.name, scene.seconds
        init = root / "init.txt"
        if scene.init:
            init.write_text(scene.init, encoding="ascii")
        elif init.exists():
            init.unlink()
        settings = {
            "HALO_DATA_ROOT": str(root.resolve()),
            "HALO_SAVE_ROOT": str(saves.resolve()),
            "HALO_EXIT_AFTER": str(seconds),
            "HALO_NO_VSYNC": "1",
            "HALO_FULLSCREEN": "0",
            "HALO_VOLUME": "0",
            # no internet play (nor its registering of invite links)
            "HALO_NET_ONLINE": "0",
            "LLVM_PROFILE_FILE": str((raw / f"{name}-%p.profraw").resolve()),
            **scene.settings,
        }
        log = work / f"{name}.log"
        print(f"pgo: {name} ({seconds} s)", flush=True)
        if use_task:
            status = run_on_desktop(args.binary, settings, seconds + MARGIN, work, log)
        else:
            status = run_directly(args.binary, settings, seconds + MARGIN, log)
        if status != 0:
            sys.exit(f"pgo: {name} " + ("did not quit" if status == -1 else f"exited with status {status}") +
                     f" (its log: {log})")
        if scene.match:
            kills = match_kills(log.read_text(encoding="utf-8", errors="replace"))
            if kills < 1:
                sys.exit(f"pgo: no match was played in {name}: nobody killed anybody (its log: {log})")
            print(f"pgo: {name}: {kills} kills", flush=True)

    profiles = sorted(glob.glob(str(raw / "*.profraw")))
    if not profiles:
        sys.exit("pgo: the instrumented build wrote no profile")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run([args.llvm_profdata, "merge", "-o", str(args.output), *map(str, args.others), *profiles],
                   check=True)
    remove_data_root(root)
    print(f"pgo: {args.output} from {len(profiles)} runs" +
          "".join(f" and {profile}" for profile in args.others))


if __name__ == "__main__":
    main()
