"""Plot a Phase 4b closed-loop serial log to a PNG and print step-response numbers.

Reads the CSV lines `time_ms,setpoint,measurement,output` that the firmware prints
(with or without the monitor's "12:37:08.266 > " time prefix). Lines starting with '#'
are comments; "# mode P" / "# mode PI" are drawn as markers on the plot.

Usage:
    python tools/plot_log.py logs/device-monitor-261126-123708.log
    python tools/plot_log.py LOG --start 10 --end 25 --title "Test 1: step response" -o docs/plots/test1.png

Needs matplotlib:  python -m pip install matplotlib
"""
import argparse
import os
import re

import matplotlib
matplotlib.use("Agg")                     # draw straight to a file, no window
import matplotlib.pyplot as plt

PREFIX = re.compile(r"^\d\d:\d\d:\d\d\.\d+ > ")
SETTLE_BAND = 3.0                          # "settled" = within ±3 % of the setpoint and stays there


def read_log(path):
    """Return the samples [(t_s, setpoint, measurement, output)] and mode changes [(t_s, mode)]."""
    samples, modes = [], []
    last_t = 0.0
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            line = PREFIX.sub("", line.strip())
            if line.startswith("# mode "):
                modes.append((last_t, line[len("# mode "):]))
                continue
            parts = line.split(",")
            if len(parts) != 4:
                continue
            try:
                t_ms, sp, meas, out = (float(p) for p in parts)
            except ValueError:
                continue                     # header line or a garbled line
            last_t = t_ms / 1000
            samples.append((last_t, sp, meas, out))
    return samples, modes


def step_segments(samples):
    """Split the samples wherever the setpoint changes."""
    segments, cur = [], []
    for s in samples:
        if cur and s[1] != cur[-1][1]:
            segments.append(cur)
            cur = []
        cur.append(s)
    if cur:
        segments.append(cur)
    return segments


def step_metrics(seg, prev_meas):
    """Settling time, overshoot and steady-state error of one setpoint step."""
    t0, sp = seg[0][0], seg[0][1]
    meas = [s[2] for s in seg]
    settle = None
    for i in range(len(seg)):
        if all(abs(m - sp) <= SETTLE_BAND for m in meas[i:]):
            settle = seg[i][0] - t0
            break
    going_up = sp > prev_meas
    peak = max(meas) if going_up else min(meas)
    overshoot = max(0.0, (peak - sp) if going_up else (sp - peak))
    tail = meas[len(meas) // 2:]               # second half of the step = "steady state"
    sse = sp - sum(tail) / len(tail)
    return t0, sp, settle, overshoot, sse, seg[-1][0] - t0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("log")
    ap.add_argument("-o", "--out", help="PNG path (default: docs/plots/<log name>.png)")
    ap.add_argument("--start", type=float, help="first second to show (log time)")
    ap.add_argument("--end", type=float, help="last second to show (log time)")
    ap.add_argument("--title", default=None)
    args = ap.parse_args()

    samples, modes = read_log(args.log)
    samples = [s for s in samples
               if (args.start is None or s[0] >= args.start) and (args.end is None or s[0] <= args.end)]
    if not samples:
        raise SystemExit("no CSV samples found (wrong file, or --start/--end outside the log?)")
    t_first = samples[0][0]
    modes = [(t, m) for t, m in modes if samples[0][0] <= t <= samples[-1][0]]

    # Numbers for the test notes
    print(f"{'t (s)':>7} {'setpoint':>8} {'settle':>8} {'overshoot':>9} {'ss error':>8} {'held':>6}")
    prev = samples[0][2]
    for seg in step_segments(samples):
        t0, sp, settle, os_, sse, held = step_metrics(seg, prev)
        settle_txt = f"{settle:.2f}s" if settle is not None else "never"
        print(f"{t0 - t_first:7.2f} {sp:7.0f}% {settle_txt:>8} {os_:8.1f}% {sse:+7.1f}% {held:5.1f}s")
        prev = seg[-1][2]

    t = [s[0] - t_first for s in samples]
    fig, (ax1, ax2) = plt.subplots(2, 1, figsize=(10, 6), sharex=True,
                                   gridspec_kw={"height_ratios": [2, 1]})
    ax1.step(t, [s[1] for s in samples], where="post", color="black", lw=1.2, ls="--", label="setpoint")
    ax1.plot(t, [s[2] for s in samples], color="tab:blue", lw=1.4, label="measured light")
    ax1.set_ylabel("light (%)")
    ax1.set_ylim(-5, 105)
    ax1.legend(loc="upper right")
    ax1.grid(alpha=0.3)

    ax2.plot(t, [s[3] for s in samples], color="tab:orange", lw=1.2)
    ax2.set_ylabel("LED PWM (%)")
    ax2.set_xlabel("time (s)")
    ax2.set_ylim(-5, 105)
    ax2.grid(alpha=0.3)

    for tm, mode in modes:
        for ax in (ax1, ax2):
            ax.axvline(tm - t_first, color="gray", lw=0.8, ls=":")
        ax1.text(tm - t_first, 102, f" {mode}", fontsize=8, color="gray", va="top")

    fig.suptitle(args.title or os.path.basename(args.log))
    fig.tight_layout()

    out = args.out or os.path.join("docs", "plots", os.path.splitext(os.path.basename(args.log))[0] + ".png")
    os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
    fig.savefig(out, dpi=120)
    print(f"saved {out}")


if __name__ == "__main__":
    main()
