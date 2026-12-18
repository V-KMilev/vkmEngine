"""Time the packaged game against the budgets a project states."""

from __future__ import annotations

from .package import Package, package
from .project import describe
from .shell import die, run


def cmd_bench(args) -> int:
    project = describe(args.project)
    plan = project.root / "bench.json"
    if not plan.is_file():
        die(f"no bench.json in {project.root}; docs/tools/testing.md says what one holds")

    # On the shipping engine, which a player's game runs on, and into vkm's own folder, apart from the project's packages.
    rc, _, game = package(Package(project, out=project.folders.build / "bench", jobs=args.jobs))
    if rc:
        return rc
    return run([game, "--bench", plan])
