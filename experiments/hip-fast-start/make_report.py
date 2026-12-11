#!/usr/bin/env python3
"""Builds REPORT.md from results.jsonl (written by run_matrix.sh) and steady.txt.

The chart is embedded in the Markdown as a base64 PNG, so the report is a single file.
Needs matplotlib.
"""
import base64, io, json, os, sys

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.patches import PathPatch
from matplotlib.path import Path

HERE = os.path.dirname(os.path.abspath(__file__))

# Categorical slots 1-4 of the reference palette, in fixed order, on a white surface.
# Checked with the palette validator: adjacent pairs pass the colour-vision and normal-vision
# floors; three of the four are below 3:1 contrast on white, which is why the totals are
# printed on the bars and every value is in the table under the chart.
SEGMENTS = [
    ("before main()", "#257de0"),
    ("hipInit", "#f47230"),
    ("first GPU use", "#00b894"),
    ("exit", "#f2a600"),
]
SURFACE, TEXT, TEXT2, GRID = "#ffffff", "#191919", "#666666", "#e6e6e6"

MODES = [
    ("warm", "Warm", "another HIP process ran a moment ago"),
    ("idle-cold", "After 6 s idle", "what a one-off process meets: the NPU has suspended"),
    ("disk-cold", "After 6 s idle, page cache dropped", "approximates the first start after boot"),
]
BUILDS = [
    ("upstream", "upstream"),
    ("patched", "patched"),
    ("patched-noscratch", "patched, scratch reserve off"),
]


def load():
    data = {}
    with open(os.path.join(HERE, "results.jsonl")) as f:
        for line in f:
            r = json.loads(line)
            data[(r["mode"], r["key"])] = r
    return data


def split(rec):
    """The four segments of one bar. The last is the remainder, so that they add up to wall."""
    m = rec["median"]
    pre, init = m["exec_to_main"], m["hipInit"]
    first = max(0.0, m["exec_to_first_result"] - pre - init)
    rest = max(0.0, m["wall"] - m["exec_to_first_result"])
    return [pre, init, first, rest]


def bar_end(x0, x1, y0, y1, rx):
    """A segment with its right-hand corners rounded: the data end of the bar."""
    rx = min(rx, (x1 - x0))
    ry = 4.0
    v = [(x0, y0), (x1 - rx, y0), (x1, y0), (x1, y0 + ry), (x1, y1 - ry), (x1, y1), (x1 - rx, y1),
         (x0, y1), (x0, y0)]
    c = [Path.MOVETO, Path.LINETO, Path.CURVE3, Path.CURVE3, Path.LINETO, Path.CURVE3, Path.CURVE3,
         Path.LINETO, Path.CLOSEPOLY]
    return Path(v, c)


def chart(data):
    # Lay the figure out in pixels (100 px per inch), then save at twice that.
    bar_h, row_h, group_gap, head_h = 18, 30, 26, 22
    left, right, top, bottom = 196, 70, 54, 44
    rows = sum(1 for m in MODES for b in BUILDS if (m[0], b[0]) in data)
    plot_h = len(MODES) * (head_h + group_gap) + rows * row_h - group_gap
    width, height = 900, top + plot_h + bottom
    plot_w = width - left - right

    fig = plt.figure(figsize=(width / 100, height / 100), dpi=100, facecolor=SURFACE)
    ax = fig.add_axes([left / width, bottom / height, plot_w / width, plot_h / height], facecolor=SURFACE)
    xmax = max(r["median"]["wall"] for r in data.values())
    step = 50 if xmax > 120 else 20
    xlim = xmax * 1.14              # room for the value printed at the end of the longest bar
    ax.set_xlim(0, xlim)
    ax.set_ylim(plot_h, 0)          # y is in pixels, growing downwards
    px = xlim / plot_w              # one pixel, in milliseconds

    for x in range(0, int(xlim) + 1, step):
        ax.plot([x, x], [0, plot_h], color=GRID, lw=1, zorder=0, solid_capstyle="butt")
        ax.text(x, plot_h + 8, f"{x}", ha="center", va="top", fontsize=9, color=TEXT2)
    ax.text(xlim / 2, plot_h + 26, "milliseconds from exec to process exit (median)", ha="center",
            va="top", fontsize=9, color=TEXT2)

    y = 0
    for mode, title, note in MODES:
        head = ax.text(-left * px + 6 * px, y + head_h / 2, title, ha="left", va="center",
                       fontsize=10, color=TEXT, fontweight="bold")
        # The note follows the title on the same line, wherever the title ends.
        ax.annotate(note, xy=(1, 0.5), xycoords=head, xytext=(8, 0), textcoords="offset points",
                    ha="left", va="center", fontsize=9, color=TEXT2)
        y += head_h
        for key, label in BUILDS:
            rec = data.get((mode, key))
            if rec is None:
                continue
            y0, y1 = y + (row_h - bar_h) / 2, y + (row_h + bar_h) / 2
            ax.text(-8 * px, y + row_h / 2, label, ha="right", va="center", fontsize=9.5, color=TEXT)
            x = 0.0
            parts = split(rec)
            last = max(i for i, v in enumerate(parts) if v > 0)
            for i, (value, (_, colour)) in enumerate(zip(parts, SEGMENTS)):
                if value <= 0:
                    continue
                x0, x1 = x, x + value
                if i != last:
                    x1 -= 2 * px     # a 2 px gap in the surface colour separates the segments
                if x1 > x0:
                    path = bar_end(x0, x1, y0, y1, 4 * px) if i == last else Path(
                        [(x0, y0), (x1, y0), (x1, y1), (x0, y1), (x0, y0)],
                        [Path.MOVETO, Path.LINETO, Path.LINETO, Path.LINETO, Path.CLOSEPOLY])
                    ax.add_patch(PathPatch(path, facecolor=colour, edgecolor="none", zorder=2))
                x += value
            ax.text(x + 6 * px, y + row_h / 2, f"{rec['median']['wall']:.0f} ms", ha="left",
                    va="center", fontsize=9.5, color=TEXT)
            y += row_h
        y += group_gap

    # Legend: one row above the plot, swatches carry the colour and the text stays in text ink.
    lx = left
    for name, colour in SEGMENTS:
        fig.patches.append(plt.Rectangle((lx / width, 1 - 30 / height), 12 / width, 12 / height,
                                         transform=fig.transFigure, facecolor=colour, edgecolor="none"))
        fig.text((lx + 18) / width, 1 - 24 / height, name, ha="left", va="center", fontsize=9.5, color=TEXT)
        lx += 18 + 8 * len(name) + 26
    for s in ax.spines.values():
        s.set_visible(False)
    ax.set_xticks([])
    ax.set_yticks([])

    buf = io.BytesIO()
    fig.savefig(buf, format="png", dpi=200, facecolor=SURFACE)
    plt.close(fig)
    return buf.getvalue()


def table(data):
    out = ["| Start | Runtime | Process wall | exec to first GPU result | before `main()` | `hipInit` | first `hipMemcpy` | exit |",
           "|---|---|---:|---:|---:|---:|---:|---:|"]
    for mode, title, _ in MODES:
        for key, label in BUILDS:
            r = data.get((mode, key))
            if r is None:
                continue
            m = r["median"]
            out.append(f"| {title} | {label} | **{m['wall']:.1f}** | {m['exec_to_first_result']:.1f} | "
                       f"{m['exec_to_main']:.1f} | {m['hipInit']:.1f} | {m['first_h2d']:.1f} | {m['teardown']:.1f} |")
    return "\n".join(out)


def main():
    data = load()
    png = chart(data)
    with open(os.path.join(HERE, "chart.png"), "wb") as f:   # for looking at; the report embeds it
        f.write(png)
    w = lambda mode, key: data[(mode, key)]["median"]["wall"]
    fr = lambda mode, key: data[(mode, key)]["median"]["exec_to_first_result"]
    runs = {mode: data[(mode, "upstream")]["runs"] for mode, _, _ in MODES}
    steady_path = os.path.join(HERE, "steady.txt")
    steady = open(steady_path).read().rstrip() if os.path.exists(steady_path) else "(not recorded)"
    body = open(os.path.join(HERE, "report_body.md")).read()
    body = body.format(
        chart="data:image/png;base64," + base64.b64encode(png).decode(),
        table=table(data), steady=steady,
        warm_up=w("warm", "upstream"), warm_new=w("warm", "patched"), warm_ns=w("warm", "patched-noscratch"),
        idle_up=w("idle-cold", "upstream"), idle_new=w("idle-cold", "patched"), idle_ns=w("idle-cold", "patched-noscratch"),
        disk_up=w("disk-cold", "upstream"), disk_new=w("disk-cold", "patched"), disk_ns=w("disk-cold", "patched-noscratch"),
        idle_first_up=fr("idle-cold", "upstream"), idle_first_new=fr("idle-cold", "patched"),
        warm_first_up=fr("warm", "upstream"), warm_first_new=fr("warm", "patched"),
        runs_warm=runs["warm"], runs_idle=runs["idle-cold"], runs_disk=runs["disk-cold"],
        idle_x=w("idle-cold", "upstream") / w("idle-cold", "patched"),
        warm_x=w("warm", "upstream") / w("warm", "patched"),
        disk_x=w("disk-cold", "upstream") / w("disk-cold", "patched"),
    )
    with open(os.path.join(HERE, "REPORT.md"), "w") as f:
        f.write(body)
    print("wrote REPORT.md (%d KiB) and chart.png" % (len(body) // 1024))


if __name__ == "__main__":
    sys.exit(main())
