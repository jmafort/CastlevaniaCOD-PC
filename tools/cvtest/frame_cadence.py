"""Compile and run the production cadence controller without launching the game."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

here = Path(__file__).resolve().parent
if len(sys.argv) > 2 and sys.argv[1] == "--build":
    sdk = Path((Path(sys.argv[2]) / "sdk_dir.txt").read_text().strip())
elif len(sys.argv) > 1:
    sdk = Path(sys.argv[1])
else:
    repo = here.parents[1]
    sdk = next(path for path in (repo / "sdk", repo.parent.parent, repo.parent / "XboxXBE-Recomp")
               if (path / "cmake/XbeRecomp.cmake").is_file())
print(f"Testing SDK at {sdk}", flush=True)
compiler = os.environ.get("CXX") or shutil.which("clang++") or shutil.which("g++")
if not compiler and os.name == "nt":
    compiler = Path(os.environ["ProgramFiles"]) / "LLVM/bin/clang++.exe"
with tempfile.TemporaryDirectory() as temp:
    exe = Path(temp) / ("cadence.exe" if os.name == "nt" else "cadence")
    subprocess.run([compiler, "-std=c++20", "-D_CRT_SECURE_NO_WARNINGS", "-I", sdk / "runtime", here / "frame_cadence.cpp", "-o", exe], check=True)
    sys.exit(subprocess.call([exe]))
