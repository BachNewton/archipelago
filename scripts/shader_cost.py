"""Counts what each of the engine's shaders costs the GPU per run, on the floor's GPU (the Radeon
780M, gfx1103), without running it: AMD's Radeon GPU Analyzer compiles each shader as the driver
would and this counts the machine instructions it becomes. The counts are the same every run,
whatever else the machine is doing, so two versions of a shader compare exactly.

    python scripts/shader_cost.py [name ...]     # e.g. sky atmosphere; all of them by default

For each shader: its registers per thread (more means fewer threads run at once), its
instructions, how many of those read memory (pictures and buffers) and how many are slow
arithmetic (exp, log, sqrt, sin, division: a quarter of the speed), and each loop's body counted
the same way, to be multiplied by how many times the source says it runs. A shader's cost per run
is roughly its instructions outside loops plus each loop's body times its passes; --work gives
how many times each runs in a frame.

Needs a dev build (for Slang's compiler) and the Radeon GPU Analyzer: `rga` on PATH, or the RGA
environment variable naming rga.exe, or ~/tools/rga/rga.exe.
"""
import csv
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SHADERS = ROOT / "engine" / "shaders"
CHIP = "gfx1103"  # the Radeon 780M
STAGES = {"vertex": "vert", "fragment": "frag", "compute": "comp"}
SLOW = re.compile(r"^v_(exp|log|sqrt|rsq|rcp|sin|cos)_")
READS = re.compile(r"^(image_|buffer_load|global_load|s_buffer_load|s_load|scratch_load|flat_load|ds_read|ds_load)")


def find_rga() -> str:
    for candidate in (os.environ.get("RGA"), shutil.which("rga"), str(Path.home() / "tools" / "rga" / "rga.exe"),
                      str(Path.home() / "tools" / "rga" / "rga")):
        if candidate and Path(candidate).is_file():
            return candidate
    sys.exit("Radeon GPU Analyzer not found: put rga on PATH or name it in the RGA environment variable.")


def find_slangc() -> str:
    """The compiler a build in this checkout uses, which CMake keeps in the build's cache."""
    for cache in sorted(ROOT.glob("build/*/CMakeCache.txt")):
        match = re.search(r"^ARCHIPELAGO_SLANGC:\w+=(.+)$", cache.read_text(encoding="utf-8"), re.MULTILINE)
        if match and Path(match[1]).is_file():
            return match[1]
    sys.exit("Slang's compiler not found: build the dev build first.")


def entry_points(shader: Path):
    """Each [shader("stage")] in the file, with the name of the function after it."""
    text = shader.read_text(encoding="utf-8")
    for match in re.finditer(r'\[shader\("(\w+)"\)\][^\n]*\n(?:\s*\[[^\n]*\n)*\s*\w+\s+(\w+)\s*\(', text):
        stage, name = match.groups()
        if stage in STAGES:
            yield stage, name


def instructions(isa: Path):
    """The listing's instructions in order, and where each label is."""
    lines, labels = [], {}
    for raw in isa.read_text(encoding="utf-8", errors="replace").splitlines():
        label = re.match(r"^(\w+):\s*$", raw)
        if label:
            labels[label.group(1)] = len(lines)
        elif raw.startswith("\t") and raw.strip() and not raw.strip().startswith("//"):
            lines.append(raw.strip().split("//")[0].strip())
    return lines, labels


def tally(lines):
    ops = [line.split()[0] for line in lines if line]
    return {
        "instructions": len(ops),
        "reads": sum(1 for op in ops if READS.match(op)),
        "slow": sum(1 for op in ops if SLOW.match(op)),
    }


def loops(lines, labels):
    """Each backward branch: a loop from its label to the branch, inner loops counted in it too."""
    found = []
    for at, line in enumerate(lines):
        parts = line.split()
        if parts and (parts[0].startswith("s_cbranch") or parts[0] == "s_branch"):
            target = labels.get(parts[-1]) if len(parts) > 1 else None
            if target is not None and target <= at:
                found.append((target, at))
    return sorted(found)


def analyze(rga: str, slangc: str, shader: Path, stage: str, entry: str, work: Path):
    spirv = work / f"{shader.stem}-{entry}.spv"
    compiled = subprocess.run([slangc, str(shader), "-I", str(SHADERS), "-target", "spirv", "-entry", entry, "-stage", stage,
                               "-O2", "-o", str(spirv)], capture_output=True, text=True)
    if compiled.returncode != 0:
        return None, compiled.stderr.strip()
    out = work / f"{shader.stem}-{entry}"
    out.mkdir()
    result = subprocess.run([rga, "-s", "vk-spv-offline", "-c", CHIP, "-a", str(out / "stats.csv"), "--isa", str(out / "isa.txt"),
                             f"--{STAGES[stage]}", str(spirv)], capture_output=True, text=True)
    stats = next(out.glob("*stats*.csv"), None)
    isa = next(out.glob("*isa*.txt"), None)
    if not stats or not isa:
        return None, (result.stdout + result.stderr).strip().splitlines()[-1:]
    with stats.open(newline="") as f:
        row = next(csv.DictReader(f))
    lines, labels = instructions(isa)
    return {"vgprs": int(row["USED_VGPRs"]), "spills": int(row["VGPR_SPILLS"]), "scratch": int(row["SCRATCH_MEM"] or 0),
            "whole": tally(lines), "loops": [tally(lines[a:b + 1]) for a, b in loops(lines, labels)]}, None


def main():
    wanted = set(sys.argv[1:])
    rga, slangc = find_rga(), find_slangc()
    print(f"Per run, on {CHIP} (Radeon 780M): registers, instructions, memory reads, slow arithmetic")
    with tempfile.TemporaryDirectory() as folder:
        work = Path(folder)
        for shader in sorted(SHADERS.glob("*.slang")):
            if wanted and shader.stem not in wanted:
                continue
            for stage, entry in entry_points(shader):
                cost, problem = analyze(rga, slangc, shader, stage, entry, work)
                name = f"{shader.stem} {entry}"
                if cost is None:
                    print(f"  {name:<34} not analyzed: {problem}")
                    continue
                w = cost["whole"]
                spills = f", {cost['spills']} SPILLED" if cost["spills"] else ""
                spills += f", {cost['scratch']} bytes in memory" if cost["scratch"] else ""
                print(f"  {name:<34} {cost['vgprs']:>3} registers{spills}; {w['instructions']:>5} instructions, "
                      f"{w['reads']:>3} reads, {w['slow']:>3} slow")
                for i, loop in enumerate(cost["loops"]):
                    print(f"  {'':<34}     loop {i + 1}: {loop['instructions']:>5} instructions, {loop['reads']:>3} reads, "
                          f"{loop['slow']:>3} slow, each pass")


if __name__ == "__main__":
    main()
