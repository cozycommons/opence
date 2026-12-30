"""Which profile a build is optimised with (tools/linux_build.py, pgo_profile), and what happens without a usable one:
a debug build goes without and says so; a release build stops in ninja, before anything is compiled, unless --pgo=off
asked for it.

    python -m pytest -q tools/test_pgo_build.py
"""

import io
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path
from types import SimpleNamespace

import pytest

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))

from tools import ci_build, linux_build, ninja_syntax  # noqa: E402

# (a clang that reads profiles whose text is "good")
CLANG = """import sys
from pathlib import Path
if "--version" in sys.argv:
    print({version!r})
for argument in sys.argv[1:]:
    if argument.startswith("-fprofile-use="):
        profile = Path(argument.split("=", 1)[1])
        if not profile.is_file() or profile.read_text() != "good":
            sys.exit(f"clang: error: Error in reading profile {{profile.name}}: unsupported format version")
"""


def clang(folder, version):
    folder.mkdir(exist_ok=True)
    (folder / "clang.py").write_text(CLANG.format(version=version), encoding="utf-8")
    if os.name == "nt":
        path, text = folder / "clang.bat", f'@"{sys.executable}" "%~dp0clang.py" %*\n'
    else:
        path, text = folder / "clang", f'#!/bin/sh\nexec "{sys.executable}" "$(dirname "$0")/clang.py" "$@"\n'
    path.write_text(text, encoding="utf-8")
    path.chmod(0o755)
    return str(path)


@pytest.fixture
def build(tmp_path, monkeypatch):
    """pgo_profile's answer and the ninja text it wrote, in a folder of its own with these committed profiles"""
    monkeypatch.chdir(tmp_path)
    monkeypatch.setattr(linux_build, "_profile_errors", {})
    (tmp_path / "pgo").mkdir()
    (tmp_path / "pgo/halo_linux.profdata").write_text("good")

    def run(version="clang version 22.1.0", release=True, pgo="use", explicit=None, own=linux_build.LINUX_PROFILE):
        cc = clang(tmp_path / re.sub(r"\W+", "-", version), version) if version else str(tmp_path / "no-clang")
        out = io.StringIO()
        n = ninja_syntax.Writer(out)
        n.variable("python", f'"{sys.executable}"')
        sln = SimpleNamespace(build_dir=Path("build"), port_release=release, port_pgo=pgo, port_pgo_profile=explicit)
        return linux_build.pgo_profile(n, sln, "linux", own, [linux_build.LINUX_PROFILE], cc), out.getvalue()

    return run


def refused(answer):
    profile, text = answer
    joined = re.sub(r" \$\n +", " ", text).replace("\\", "/")
    return profile == Path("build/linux/no-usable-profile") and \
        "build build/linux/no-usable-profile: linux_no_profile" in joined


# the compiler, the committed profile's text (None: there is none) and what is said
UNUSABLE = {
    "too-old": ("clang version 21.1.0", "good", "is clang 21"),
    "not-a-clang": ("gcc (GCC) 15.2.0", "good", "cannot tell which clang"),
    "no-compiler": (None, "good", "cannot tell which clang"),
    "no-profile": ("clang version 22.1.0", None, "no profile in pgo"),
    "damaged-or-too-new-a-profile": ("clang version 22.1.0", "bad", "unsupported format version"),
}


@pytest.mark.parametrize("case", UNUSABLE)
def test_only_a_debug_build_goes_without(build, capsys, case):
    version, profile, says = UNUSABLE[case]
    if profile:
        Path("pgo/halo_linux.profdata").write_text(profile)
    else:
        Path("pgo/halo_linux.profdata").unlink()
    assert build(version, release=False) == (None, '%s\n' % f'python = "{sys.executable}"')
    assert says in capsys.readouterr().err
    answer = build(version)
    assert refused(answer), answer
    assert says in re.sub(r" \$\n +", " ", answer[1])
    # asked for, a release build without is made
    assert build(version, pgo="off")[0] is None


@pytest.mark.skipif(not shutil.which("ninja"), reason="no ninja")
def test_ninja_stops_and_says_why(build):
    profile, text = build("clang version 21.1.0")
    # (a unit as the builds make them: its profile is an implicit input)
    text += f"rule cc\n  command = $python -c \"open('compiled', 'w')\"\nbuild unit.o: cc | {profile.as_posix()}\n"
    Path("build.ninja").write_text(text, encoding="utf-8")
    result = subprocess.run(["ninja", "unit.o"], capture_output=True, text=True)
    assert result.returncode and not Path("compiled").exists()
    said = result.stdout + result.stderr
    assert "is clang 21; the profiles in pgo need clang 22 or later" in said and "--pgo=off builds without it" in said


@pytest.mark.parametrize("version, warns", [("clang version 22.1.0", False), ("clang version 24.0.0git", True)])
def test_a_later_clang_uses_the_profile_and_says_so(build, capsys, version, warns):
    assert build(version)[0] == linux_build.LINUX_PROFILE
    said = capsys.readouterr().err
    assert ("WARNING: pgo/halo_linux.profdata was recorded with LLVM 22" in said) == warns, said


def test_a_profile_given_by_name_is_checked_too(build, capsys):
    good, bad = Path("mine.profdata"), Path("other.profdata")
    good.write_text("good")
    bad.write_text("bad")
    assert build(explicit=good)[0] == good
    assert not capsys.readouterr().err
    assert build("clang version 24.0.0", explicit=good)[0] == good
    assert "does not say which LLVM recorded it" in capsys.readouterr().err
    # not left out in a debug build either: it was asked for
    for release in (True, False):
        assert refused(build(explicit=bad, release=release))
        assert refused(build(explicit=Path("absent.profdata"), release=release))
        assert refused(build(None, explicit=good, release=release))


def test_a_profile_still_to_be_trained_is_not_read(build):
    own = Path("pgo/halo_windows.profdata")
    assert build(pgo="train", own=own)[0] == own
    own.write_text("bad")
    assert refused(build(pgo="train", own=own))


def test_every_build_waits_for_its_profile():
    """a refused profile stops a build only as an input of what is compiled"""
    waits = {"linux_build.py": "emit(obj_dir, output, cflags, ldflags, [profile] if profile else [], validator)",
             "windows_build.py": "lto_cflags + [OPTIMISATION] if lto_cflags else [], [], [profile] if profile else [])",
             "android_build.py": "    if profile:\n        tool_implicit.append(profile)\n",
             "web_build.py": "n.build(outputs=profile, rule=\"web_profile\", inputs=recorded, implicit=[BUILD_SUPPORT])"}
    for name, text in waits.items():
        source = (ROOT / "tools" / name).read_text(encoding="utf-8")
        assert text in source, name
        assert "pgo_profile(n, sln, " in source, name


def test_the_map_validator_waits_for_the_profile():
    """its program is compiled with the profile too (posix_extra), beside the game's objects"""
    source = (ROOT / "tools" / "linux_build.py").read_text(encoding="utf-8")
    edge = source[source.index("outputs=tool_object,"):].split("n.build(")[0]
    assert "posix_extra" in edge
    assert "*implicit_inputs]" in edge


@pytest.mark.parametrize("arguments, pgo", [([], "use"), (["--pgo=off"], "off")])
def test_ci_builds_a_release_without_one_only_when_asked(monkeypatch, arguments, pgo):
    commands = []

    def run(command, cwd=None):
        commands.append(command)
        raise SystemExit

    monkeypatch.setattr(ci_build, "run", run)
    monkeypatch.setattr(sys, "argv", ["ci_build.py", "windows", "release", *arguments])
    with pytest.raises(SystemExit):
        ci_build.main()
    assert "--release" in commands[0] and f"--pgo={pgo}" in commands[0]
