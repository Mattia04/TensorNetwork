"""Draws where the time of one run goes, from the profile files of all its ranks."""

import argparse
from pathlib import Path

import matplotlib.pyplot as plt
import numpy as np
import pandas as pd
import seaborn as sns
from matplotlib.axes import Axes
from pypalettes import load_palette

REPO = Path(__file__).resolve().parent.parent
PROFILES = REPO / "profiles"

DARK, TEAL, LIGHT_TEAL, STONE, SAND, COPPER = load_palette("X33")
STYLE = {
    "font.family": ["Arial", "Helvetica", "DejaVu Sans"],
    "font.size": 10,
    "legend.fontsize": 10,
    "text.color": DARK,
    "axes.edgecolor": DARK,
    "axes.labelcolor": DARK,
    "axes.labelsize": 10,
    "axes.linewidth": 0.5,
    "axes.spines.left": False,
    "axes.spines.right": False,
    "axes.spines.top": False,
    "xtick.bottom": True,
    "xtick.color": DARK,
    "xtick.labelsize": 10,
    "xtick.major.size": 3,
    "xtick.major.width": 0.5,
    "ytick.color": DARK,
    "ytick.labelsize": 10,
}

# Sizes in inches: 7.2 is the full text width of a journal page (183 mm). Long scope names
# widen the figure, so the plot keeps at least MIN_PLOT.
WIDTH = 7.2
MIN_PLOT = 2.0
ROW = 0.31
COLUMN = 0.84
TOP = 1.05
BOTTOM = 0.6

MAIN_SHARE = 0.8  # the longest scopes are highlighted until they reach this share
SHORT_RUN_S = 4.5e-6  # below this, the timer's own ~45 ns are more than 1% of a run


def newest_run() -> Path:
    """The folder in profiles/ whose CSV was written last."""
    files = list(PROFILES.glob("*/profile_rank*.csv"))
    if not files:
        raise SystemExit(f"no profiles in {PROFILES}")
    return max(files, key=lambda file: file.stat().st_mtime).parent


def read_run(folder: Path) -> pd.DataFrame:
    """Every rank's rows in one table, with a `rank` column added."""
    files = sorted(folder.glob("profile_rank*.csv"))
    if not files:
        raise SystemExit(f"no profile_rank*.csv in {folder}")
    # Only an empty `parents` is a missing value: scopes can be called `null` or `1`.
    tables = [
        pd.read_csv(
            file,
            dtype={"scope": str, "parents": str},
            keep_default_na=False,
            na_values={"parents": [""]},
        ).assign(rank=file.stem.removeprefix("profile_rank"))
        for file in files
    ]
    rows = pd.concat(tables, ignore_index=True)
    if rows.empty:
        raise SystemExit(f"no finished scopes in {folder}")
    return rows


def format_seconds(seconds: float) -> str:
    """A time with a readable unit, e.g. `2.9 ms`."""
    units = (("h", 3600), ("min", 60), ("s", 1), ("ms", 1e-3), ("µs", 1e-6))
    for unit, size in units:
        if seconds >= 0.9995 * size:  # rounds to 1 of this unit, not to 1000 of the next
            return f"{seconds / size:.3g} {unit}"
    return f"{seconds / 1e-9:.3g} ns"


def format_share(part: float, whole: float) -> str:
    """`part / whole` in percent; a dash if the scope was too short for the clock."""
    return f"{part / whole:.0%}" if whole > 0 else "–"


def new_figure(
    names: list[str], title: str, subtitle: str, columns: dict[str, list[str]]
) -> Axes:
    """Empty axes with one row per name, and the exact values in columns beside them."""
    height = TOP + ROW * len(names) + BOTTOM
    left = 0.2 + 0.08 * max(len(name) for name in names)
    around = left + COLUMN * len(columns) + 0.1
    width = max(WIDTH, around + MIN_PLOT)
    plot_width = width - around
    figure = plt.figure(figsize=(width, height))
    axes = figure.add_axes(
        (left / width, BOTTOM / height, plot_width / width, ROW * len(names) / height)
    )
    axes.set_ylim(len(names) - 0.5, -0.5)
    axes.set_yticks(range(len(names)), names, ha="left", va="center", parse_math=False)
    axes.tick_params(axis="y", length=0, pad=72 * (left - 0.1))
    figure.text(0.1 / width, 1 - 0.25 / height, title, size=12, weight="bold")
    figure.text(0.1 / width, 1 - 0.48 / height, subtitle)

    for number, (header, values) in enumerate(columns.items(), start=1):
        x = 1 + number * COLUMN / plot_width
        across = axes.get_yaxis_transform()  # x in axes widths, y in rows
        axes.text(x, -0.75, header, transform=across, ha="right", weight="bold")
        for y, value in enumerate(values):
            axes.text(x, y, value, transform=across, ha="right", va="center")
    return axes


def add_key(axes: Axes) -> None:
    """The meaning of each colour, in the top right corner of the figure."""
    axes.figure.legend(
        loc="upper right",
        ncols=2,
        frameon=False,
        borderaxespad=0.4,
        handlelength=1,
        handletextpad=0.5,
        columnspacing=1.5,
    )


def plot_breakdown(rows: pd.DataFrame) -> Axes:
    """Self time of each scope, summed over threads."""
    times = rows.groupby("scope")["self_s"].sum().sort_values(ascending=False)
    shares = times / times.sum()
    main = shares.cumsum() - shares < MAIN_SHARE
    axes = new_figure(
        list(times.index),
        "Time breakdown",
        "Self time of each scope, summed over all threads",
        {
            "share": [f"{share:.1%}" for share in shares],
            "self time": [format_seconds(time) for time in times],
        },
    )
    y = np.arange(len(times))
    for group, color in ((main, TEAL), (~main, SAND)):
        if group.any():  # with few scopes, all of them can be main
            share = f"{shares[group].sum():.1%} of the time"
            axes.barh(y[group], times[group], height=0.6, color=color, label=share)
    add_key(axes)
    axes.set_xlabel("self time (s)")
    return axes


def call_tree(times: pd.Series, parents: dict[str, str]) -> list[tuple[int, str]]:
    """Every scope once, below its parent, as (depth, scope); longest first."""
    order: list[tuple[int, str]] = []
    placed: set[str] = set()

    def place(scope: str, depth: int) -> None:
        if scope in placed:  # also stops scopes that call each other
            return
        placed.add(scope)
        order.append((depth, scope))
        for child in times.index:
            if parents.get(child) == scope:
                place(child, depth + 1)

    for scope in times.index:
        if scope not in parents:
            place(scope, 0)
    for scope in times.index:  # scopes that only call each other have no root
        place(scope, 0)
    return order


def plot_nesting(rows: pd.DataFrame) -> Axes:
    """Total time of each scope, split into its own work and its nested scopes."""
    times = rows.groupby("scope")[["total_s", "self_s"]].sum()
    times = times.sort_values("total_s", ascending=False)
    first = rows.dropna(subset="parents").groupby("scope")["parents"].first()
    tree = call_tree(times["total_s"], first.str.split(";").str[0].to_dict())
    times = times.loc[[scope for _, scope in tree]]
    axes = new_figure(
        ["    " * depth + scope for depth, scope in tree],
        "Nesting",
        "Total time of each scope, summed over all threads; indented below its parent",
        {
            "total": [format_seconds(time) for time in times["total_s"]],
            "own work": [
                format_share(own, total)
                for own, total in zip(times["self_s"], times["total_s"], strict=True)
            ],
        },
    )
    y = range(len(times))
    nested = times["total_s"] - times["self_s"]
    axes.barh(y, times["self_s"], height=0.6, color=TEAL, label="own work")
    axes.barh(
        y, nested, left=times["self_s"], height=0.6, color=SAND, label="nested scopes"
    )
    add_key(axes)
    axes.set_xlabel("total time (s)")
    return axes


def plot_balance(rows: pd.DataFrame) -> Axes | None:
    """Self time of each thread over the mean of its scope; None without parallel work."""
    groups = rows.groupby("scope")["self_s"]
    # A scope too short for the clock has mean 0, so no ratio to it.
    shared = rows[(groups.transform("count") > 1) & (groups.transform("sum") > 0)]
    if shared.empty:
        return None
    times = shared.groupby("scope")["self_s"].agg(["count", "mean", "max", "idxmax"])
    times = times.sort_values("max", ascending=False)
    slowest = rows.loc[times["idxmax"]]
    axes = new_figure(
        list(times.index),
        "Balance between threads",
        "Self time of each thread, relative to the mean of its scope (line)",
        {
            "threads": [str(count) for count in times["count"]],
            "slowest": [
                f"r{rank} t{thread}"
                for rank, thread in zip(slowest["rank"], slowest["thread"], strict=True)
            ],
            "time": [format_seconds(time) for time in times["max"]],
            "max / mean": [f"{x:.2f}" for x in times["max"] / times["mean"]],
        },
    )
    axes.axvline(1, color=DARK, lw=0.5)
    ratio = shared["self_s"] / shared["scope"].map(times["mean"])
    y = times.index.get_indexer(shared["scope"])
    axes.scatter(ratio, y, s=30, color=TEAL, alpha=0.6, lw=0, zorder=3, label="thread")
    axes.scatter(
        times["max"] / times["mean"],
        range(len(times)),
        s=30,
        color=COPPER,
        zorder=4,
        label="slowest thread",
    )
    add_key(axes)
    # Symmetric around 1 down to 0, and never so narrow that noise looks like imbalance.
    reach = max(0.25, 1.1 * (ratio - 1).abs().max())
    axes.set_xlim(max(0, 1 - reach), 1 + reach)
    axes.set_xlabel("self time / mean of the scope")
    return axes


def plot_run_times(rows: pd.DataFrame) -> Axes:
    """Mean time of one run of each scope, with one standard deviation each way."""
    count = rows.groupby("scope")["count"].sum()
    mean = rows.groupby("scope")["total_s"].sum() / count
    # Spread over all threads: each thread's own, plus the distance between their means.
    distance = rows["mean_s"] - rows["scope"].map(mean)
    squares = (rows["count"] - 1) * rows["stddev_s"] ** 2 + rows["count"] * distance**2
    stddev = np.sqrt(squares.groupby(rows["scope"]).sum() / (count - 1).clip(lower=1))
    runs = pd.DataFrame({"count": count, "average": mean, "stddev": stddev})
    runs = runs.sort_values("average", ascending=False)

    axes = new_figure(
        list(runs.index),
        "Time of one run",
        "Mean and one standard deviation each way, log scale",
        {
            "runs": [f"{count:,}" for count in runs["count"]],
            "mean": [format_seconds(time) for time in runs["average"]],
            "std dev": [
                format_seconds(row.stddev) if row.count > 1 else "–"
                for row in runs.itertuples(index=False, name="Run")
            ],
        },
    )
    # A log axis has no 0: scopes too short for the clock get no point.
    left = min(SHORT_RUN_S, runs["average"].where(runs["average"] > 0).min()) / 5
    right = 3 * max(SHORT_RUN_S, (runs["average"] + runs["stddev"]).max())
    colors = np.where(runs["average"] < SHORT_RUN_S, COPPER, TEAL)
    y = range(len(runs))
    # For the same reason, a spread wider than the mean runs to the edge of the plot.
    low = (runs["average"] - runs["stddev"]).clip(lower=left)
    axes.hlines(y, low, runs["average"] + runs["stddev"], color=colors, lw=1)
    axes.scatter(runs["average"], y, s=30, color=colors, zorder=3)
    axes.axvline(
        SHORT_RUN_S,
        color=COPPER,
        lw=0.5,
        ls=(0, (4, 3)),
        label="timer cost above 1% on the left",
    )
    add_key(axes)
    axes.set_xscale("log")
    axes.set_xlim(left, right)
    axes.minorticks_off()
    axes.set_xlabel("time per run (s)")
    return axes


def main() -> None:
    """Reads the command line and draws every figure of one run."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "folder", nargs="?", type=Path, help="run folder (default: newest in profiles/)"
    )
    folder = (parser.parse_args().folder or newest_run()).resolve()
    rows = read_run(folder)

    sns.set_theme(style="white", rc=STYLE)
    output = folder / "figures"
    output.mkdir(exist_ok=True)
    for name, plot in (
        ("breakdown", plot_breakdown),
        ("nesting", plot_nesting),
        ("balance", plot_balance),
        ("run_times", plot_run_times),
    ):
        file = output / f"{name}.svg"
        axes = plot(rows)
        if axes is None:
            file.unlink(missing_ok=True)  # of an earlier drawing
        else:
            axes.figure.savefig(file)
    print(f"figures written to {output}")


if __name__ == "__main__":
    main()
