"""Compares how long builds of the renderer take to draw, and whether their pictures are the same.

    python tools/compare_speed.py NAME=PLUGINS NAME=PLUGINS ... [--rounds N] [--also PLUGINS] [--case CASE ...]

PLUGINS is the folder plugin/usd of a build tree, and the first one is what the others are compared with. All are run by
one build/tests/render_benchmark, in turns, so that something else on the machine slows all of them. The first one also
runs a second time, as `again`: a difference no larger than that one is noise. --also is a folder with usdcc Render,
which full-frame styles need. Nothing else should run meanwhile.
"""

import argparse
import collections
import os
import statistics
import subprocess
import sys
from pathlib import Path

BENCHMARK = Path(__file__).resolve().parent.parent / "build" / "tests" / "render_benchmark"
CASES = ["meshes", "dense", "prims", "instances", "smoke", "meshes:watercolor", "meshes:pixel", "meshes:objects"]


def measure(benchmark, plugins, also, case, steps):
    """Yields the step, the milliseconds and the hash of each picture."""
    folders = [str(Path(folder).resolve()) for folder in [plugins, *also]]
    if not (Path(folders[0]) / "hdUsdccNpr").is_dir():
        sys.exit(f"There is no renderer in {plugins}")
    environment = {**os.environ, "PXR_PLUGINPATH_NAME": os.pathsep.join(folders)}
    result = subprocess.run([benchmark, "--steps", str(steps), case], env=environment, capture_output=True, text=True)
    if result.returncode != 0:
        sys.exit(f"{case} fails with {plugins}:\n{result.stdout}{result.stderr}")
    for line in result.stdout.splitlines():
        if line.count(";") == 3:
            _, step, milliseconds, picture = line.split(";")
            yield step, float(milliseconds), picture


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("builds", nargs="+", metavar="NAME=PLUGINS")
    parser.add_argument("--rounds", type=int, default=3)
    parser.add_argument("--steps", type=int, default=8, help="pictures of each kind in a round")
    parser.add_argument("--also", action="append", default=[], metavar="PLUGINS")
    parser.add_argument("--case", action="append", metavar="CASE")
    parser.add_argument("--benchmark", type=Path, default=BENCHMARK)
    arguments = parser.parse_args()
    if any("=" not in build for build in arguments.builds):
        parser.error("a build is NAME=PLUGINS")
    builds = dict(build.split("=", 1) for build in arguments.builds)
    first = next(iter(builds))
    builds["again"] = builds[first]

    times = collections.defaultdict(list)
    pictures = collections.defaultdict(list)
    names = list(builds)
    print(f"{'':32}" + "".join(f"{name:>20}" for name in names))
    for case in arguments.case or CASES:
        for turn in range(arguments.rounds):
            start = turn % len(names)
            order = names[start:] + names[:start]
            for name in order if turn % 2 else reversed(order):
                for step, milliseconds, picture in measure(
                    arguments.benchmark, builds[name], arguments.also, case, arguments.steps
                ):
                    times[case, step, name].append(milliseconds)
                    pictures[case, step, name].append(picture)
        for step in dict.fromkeys(step for of, step, _ in times if of == case):
            base = statistics.median(times[case, step, first])
            text = f"{case + ' / ' + step:32}{base:17.1f} ms"
            for name in names[1:]:
                own = statistics.median(times[case, step, name])
                same = pictures[case, step, name] == pictures[case, step, first]
                text += f"{own:9.1f} {100 * (own / base - 1):+5.0f} %{'   ' if same else ' * '}"
            print(text, flush=True)
    print("* has another picture")


if __name__ == "__main__":
    main()
