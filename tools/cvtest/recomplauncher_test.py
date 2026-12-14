"""Exercise RecompLauncher's packaged setup and play contract against the player's copies in place.
Usage: python -I recomplauncher_test.py <archive> <USA ISO> <European ISO> [extracted USA disc]
"""
import json
import os
import shutil
import subprocess
import sys
import tomllib
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import cvtest  # noqa: E402
import launcher_test as lt  # noqa: E402


def check(ok, message):
    if not ok:
        raise RuntimeError(message)


def exercise(pkg, env, usa, eu, folder=None):
    name = "recomplauncher.json"
    spec = json.loads((pkg / name).read_text(encoding="utf-8"))
    check(spec == json.loads((HERE.parents[1] / name).read_text(encoding="utf-8")), "outdated manifest")
    check(spec["format"] == 1 and spec["repo"] == "jmafort/CastlevaniaCOD-PC", "manifest identity")
    check(spec["inputs"][0]["check"] == {"file": "default.xbe", "xdvdfs": "default.xbe"}, "disc checks")
    check(spec["config"][0]["file"] == [{"path": "{install}/castlevania.toml"}], "wrong settings path")
    check(spec["saves"] == ["{install}/hdd/E/UDATA/4b4e002d"], "wrong save path")
    settings = {s["id"]: s for s in spec["settings"]}
    check(len(settings) == len(spec["settings"]), "duplicate setting")
    for row in settings.values():
        for variant in [row["defaults"], *(c["set"] for c in row["choices"])]:
            tomllib.loads("\n".join(f"{k} = {v}" for k, v in variant.items()))
    for phase in ("prepare", "start"):
        action = spec[phase]
        check(action["program"] == ["Castlevania.exe", "Castlevania"] and not action.get("args"), phase)
        check(action["env"]["XBE_GAME_PATH"] == "{input:game}", phase)
    check("XBE_PREPARE_ONLY" not in spec["start"]["env"], "Play would only prepare")
    env = dict(env, XBE_BACKGROUND="1", CV_NO_OPEN="1", RECOMPLAUNCHER="1", XBE_NO_PADS="1")

    def launch_env(phase, path):
        return dict(env, **{k: v.replace("{input:game}", str(path)) for k, v in spec[phase]["env"].items()})

    def prepare(path, valid, timeout):
        r = subprocess.run([str(pkg / ("Castlevania" + lt.EXE))], cwd=pkg, env=launch_env("prepare", path),
                           capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=timeout)
        print(f"setup {path.name} ({r.returncode})\n{r.stdout.strip()}", flush=True)
        if valid:
            check(r.returncode == 0 and "progress 1 " in r.stdout, f"setup failed: {r.stderr[-700:]}")
        else:
            check(r.returncode != 0 and "wrong-input game " in r.stdout, "bad copy accepted or missing diagnostic")

    # Neither missing input nor a bad selection may fall through to another disc.
    wrong = pkg.parent / "wrong.iso"
    wrong.write_bytes(b"not a game")
    prepare(wrong, False, 30)
    prepare(pkg / "assets", False, 30)
    prepare(eu, True, 1800)
    check("handed to CastlevaniaEU" in lt.log_text(pkg), "EU handoff missing")
    check((pkg / ("CastlevaniaEU" + cvtest.CODE)).is_file(), "no European game code")
    prepare(usa, True, 1800)
    code = pkg / ("Castlevania" + cvtest.CODE)
    stamp = code.stat().st_mtime_ns
    if folder:
        prepare(folder, True, 30)
    prepare(usa, True, 30)
    check(code.stat().st_mtime_ns == stamp, "a second setup rebuilt current code")
    check(not any(f.suffix.lower() in (".iso", ".xbe") for f in (pkg / "assets").iterdir()), "copied the input")
    check(not (pkg / "hdd").exists(), "setup started the game")

    # Apply choices exactly as the launcher writes TOML, then play until a new save exists.
    picked = {}
    for key, label in (("widescreen", "Auto"), ("button_layout", "PS2"), ("speed_up", "4×")):
        picked.update(next(c["set"] for c in settings[key]["choices"] if c["label"] == label))
    values = tomllib.loads("\n".join(f"{k} = {v}" for k, v in picked.items()))
    check(cvtest.run(str(HERE / "scenarios" / "newgame-timed.json"), None, False, install=pkg,
                     env=launch_env("start", usa), overrides=values), "Play failed")
    check(code.stat().st_mtime_ns == stamp, "Play rebuilt current code")
    check(all(lt.settings(pkg).get(k) == v for k, v in values.items()), "settings changed")
    saves = Path(spec["saves"][0].replace("{install}", str(pkg)))
    check(any(f.stat().st_size for f in saves.glob("*/C2Save.dat")), "no save in the advertised backup folder")


def main():
    if len(sys.argv) not in (4, 5):
        print(__doc__)
        return 2
    release, *copies = [Path(arg).resolve() for arg in sys.argv[1:]]
    installed = lt.setup(release, "recomplauncher")
    if not installed:
        return 2
    root, pkg, env, _ = installed
    exercise(pkg, env, *copies)
    shutil.rmtree(root, ignore_errors=True)
    print("RecompLauncher setup, play, settings and saves passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
