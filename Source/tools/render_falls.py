#!/usr/bin/env python3
"""Stick-figure contact sheets for the behaviour-layer suite.

    ./build-native/tests/euphoria_test falls.csv
    python3 tools/render_falls.py falls.csv out_dir

Each sheet shows one scenario from the side (top row) and from the front
(bottom row). Blue is the character's left side, red the right. Needs numpy
and matplotlib. This is a development aid: it shows what the simulation did,
not what the game will render.
"""
import os
import sys

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np

BEHAVIOUR = ["passive", "v0.41 reflex", "stagger", "catch fall", "airborne", "roll-up", "on ground", "calm"]
ARM = ["relaxed", "balance", "brace", "protect", "absorb", "wound", "flail", "aim", "support grip"]
SCENARIOS = {
    0: ("Dying stagger: pistol to the chest from the front", [0.05, 0.12, 0.2, 0.3, 0.4, 0.55, 0.7, 0.9, 1.1, 1.4, 2.0]),
    1: ("Dying stagger: shot in the back", [0.05, 0.12, 0.2, 0.3, 0.4, 0.55, 0.7, 0.9, 1.1, 1.4, 2.0]),
    2: ("Dying stagger: left arm hit from the side", [0.05, 0.12, 0.2, 0.3, 0.4, 0.55, 0.7, 0.9, 1.1, 1.4, 2.0]),
    3: ("Dying stagger: right thigh hit from the front", [0.05, 0.12, 0.2, 0.3, 0.4, 0.55, 0.7, 0.9, 1.1, 1.4, 2.0]),
    4: ("Dying stagger: two more bullets at 0.35 s and 0.70 s", [0.05, 0.2, 0.34, 0.4, 0.5, 0.69, 0.75, 0.9, 1.1, 1.4, 2.0]),
    5: ("Living fall backward with a chest wound", [0.05, 0.2, 0.35, 0.5, 0.8, 1.1, 1.4, 1.8, 2.2, 3.0]),
    6: ("Living fall forward after a shove", [0.05, 0.2, 0.35, 0.5, 0.8, 1.1, 1.4, 1.8, 2.2, 3.0]),
    7: ("Living fall backward with a thigh wound", [0.05, 0.2, 0.35, 0.5, 0.8, 1.1, 1.4, 1.8, 2.2, 3.0]),
    8: ("Living ped thrown by a blast", [0.1, 0.3, 0.5, 0.7, 0.9, 1.1, 1.3, 1.6, 2.2, 3.8]),
    9: ("Living ped hit by a car", [0.1, 0.2, 0.3, 0.45, 0.6, 0.8, 1.0, 1.3, 2.0, 3.6]),
}


def draw(ax, row, h, v):
    joints = row[2:35].reshape(11, 3)
    tips = row[35:47].reshape(4, 3)
    hips, chest, head, lua, lfa, rua, rfa, lth, lca, rth, rca = joints
    lh, rh, lf, rf = tips
    spine = head - chest
    top = head + spine / max(np.linalg.norm(spine), 1e-6) * 0.2

    def seg(a, b, colour, width=2):
        ax.plot([a[h], b[h]], [a[v], b[v]], color=colour, lw=width, solid_capstyle="round")

    seg(hips, chest, "k", 3); seg(chest, head, "k", 3); seg(head, top, "k", 5)
    seg(chest, lua, "0.6", 1); seg(chest, rua, "0.6", 1); seg(hips, lth, "0.6", 1); seg(hips, rth, "0.6", 1)
    seg(lua, lfa, "tab:blue"); seg(lfa, lh, "tab:blue"); seg(rua, rfa, "tab:red"); seg(rfa, rh, "tab:red")
    seg(lth, lca, "tab:blue", 3); seg(lca, lf, "tab:blue", 3); seg(rth, rca, "tab:red", 3); seg(rca, rf, "tab:red", 3)


def sheet(data, scenario, out):
    title, times = SCENARIOS.get(scenario, ("Scenario %d" % scenario, [0.1, 0.3, 0.6, 0.9, 1.2, 1.5, 2.0, 3.0]))
    rows = data[data[:, 0] == scenario]
    if not len(rows):
        return False
    start = rows[0][2:5]
    fig, axes = plt.subplots(2, len(times), figsize=(2.3 * len(times), 6.0))
    for k, t in enumerate(times):
        row = rows[int(np.argmin(np.abs(rows[:, 1] - t)))]
        hips = row[2:5]
        for r, (h, v) in enumerate([(1, 2), (0, 2)]):
            ax = axes[r, k]
            draw(ax, row, h, v)
            ax.plot([hips[h] - 1.2, hips[h] + 1.2], [0, 0], color="saddlebrown", lw=1)
            ax.plot([start[h], start[h]], [0, 0.06], color="green", lw=2)
            ax.set_xlim(hips[h] - 1.1, hips[h] + 1.1); ax.set_ylim(-0.15, 2.05)
            ax.set_aspect("equal"); ax.set_xticks([]); ax.set_yticks([])
        axes[0, k].set_title("%.2f s  %s\ntone %.2f  steps %d\nL %s / R %s" % (
            row[1], BEHAVIOUR[int(row[47])], row[48], int(row[50]), ARM[int(row[53])], ARM[int(row[54])]), fontsize=7)
        axes[1, k].set_xlabel("moved %.2f m" % np.linalg.norm(hips[:2] - start[:2]), fontsize=7)
    axes[0, 0].set_ylabel("side view", fontsize=8); axes[1, 0].set_ylabel("front view", fontsize=8)
    fig.suptitle(title + "   (green tick: where the body started)", fontsize=10)
    fig.tight_layout(); fig.savefig(out, dpi=80); plt.close(fig)
    return True


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    data = np.loadtxt(sys.argv[1], delimiter=",", ndmin=2)
    os.makedirs(sys.argv[2], exist_ok=True)
    for scenario in sorted(set(data[:, 0].astype(int))):
        path = os.path.join(sys.argv[2], "fall-%02d.png" % scenario)
        if sheet(data, scenario, path):
            print(path)


if __name__ == "__main__":
    main()
