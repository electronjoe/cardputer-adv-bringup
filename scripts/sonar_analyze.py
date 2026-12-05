#!/usr/bin/env python3
"""Analyse a sonar recording from scripts/sonar_record.py.

  make sonar-analyze NAME=desk     # reads out/sonar/desk.npz, writes out/sonar/desk/

Works on the raw frames, so it sees the whole 50 ms period (0-8.6 m of
range), not just the 2.5 m the device shows. Writes:

  profile.png         the still room's echo profile over the whole period, and
                      how much each distance wobbles when nothing moves
  waterfall_room.png  change against the still room: distance x time
  waterfall_ping.png  change since the previous ping: distance x time
  phases.png          for each guided phase, how much each distance changed
  summary.txt         numbers: missed frames, room decay, where change first
                      appears in each phase

The question it answers: when a hand moves at distance d, where does the
echo profile change? Only at d and beyond (echoes via the hand, shadowed
walls), or also nearer than d? With a ping every 50 ms, the room's
reverberation from earlier pings can carry the change to any distance.
"""

import argparse
import os

import numpy as np

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402

RATE = 48000
FRAME = 2400
CHIRP = 480
SPEED = 343.0
M_PER_BIN = SPEED / (2 * RATE)
DIRECT_M = 0.025
SHOWN_BINS = 700  # what the device plots (2.5 m)
GATE = 70
BANDS = [(16000.0, 19500.0), (11000.0, 16000.0)]  # sonar::kBands


def bin_to_m(k):
    return k * M_PER_BIN + DIRECT_M / 2


def chirp(band):
    """sonar::chirp_at, sampled: Tukey-windowed linear chirp."""
    f0, f1 = BANDS[band]
    t = np.arange(CHIRP) / RATE
    T = CHIRP / RATE
    x = np.sin(2 * np.pi * (f0 * t + (f1 - f0) / (2 * T) * t * t))
    ramp = 0.25 * T / 2
    w = np.ones(CHIRP)
    edge = np.minimum(t, T - t)
    m = edge < ramp
    w[m] = 0.5 - 0.5 * np.cos(np.pi * edge[m] / ramp)
    return w * x


def reference(band):
    """The device's receive reference: chirp x Hann, scaled to echo amplitude."""
    c = chirp(band)
    hann = 0.5 - 0.5 * np.cos(2 * np.pi * np.arange(CHIRP) / (CHIRP - 1))
    return c * hann / np.sum(c * c * hann)


def circular_cir(frames, band):
    """CIR over the whole period: cir[l] = sum_m x[(l + m) % N] ref[m]."""
    ref = np.zeros(FRAME)
    ref[:CHIRP] = reference(band)
    f0, _ = BANDS[band]
    X = np.fft.rfft(frames.astype(np.float64), axis=1)
    freqs = np.fft.rfftfreq(FRAME, 1 / RATE)
    X[:, freqs < f0 - 3000] = 0  # the device's high-pass, ideal
    return np.fft.irfft(X * np.conj(np.fft.rfft(ref)), n=FRAME, axis=1)


def db(x):
    return 10 * np.log10(np.maximum(x, 1e-30))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("name")
    ap.add_argument("--dir", default="out/sonar")
    ap.add_argument("--max-m", type=float, default=3.0, help="range shown in the waterfalls")
    args = ap.parse_args()

    data = np.load(os.path.join(args.dir, args.name + ".npz"))
    out = os.path.join(args.dir, args.name)
    os.makedirs(out, exist_ok=True)
    frames, label, t = data["frames"], data["label"], data["t"]
    names = [str(n) for n in data["phase_names"]]
    seq = data["seq"]
    band = int(np.bincount(data["band"]).argmax())
    lines = []

    def say(s=""):
        print(s)
        lines.append(s)

    say(f"recording {args.name}: {len(frames)} frames, {t[-1]:.1f} s, band {BANDS[band]}")
    say(f"volume {data['volume'][0]}%, gain {3 * data['gain'][0]} dB, "
        f"input peak {np.abs(frames).max() / 327.67:.0f}%")
    gaps = np.diff(seq) - 1
    say(f"missed frames: {int(gaps.sum())} in {int((gaps > 0).sum())} gaps")
    if np.any(data["band"] != band) or np.any(data["volume"] != data["volume"][0]) or np.any(
            data["gain"] != data["gain"][0]):
        say("WARNING: settings changed during the recording; using the most common band")

    cir = circular_cir(frames, band)
    # Bin 0 = the direct path: the strongest arrival, on average.
    lag = int(np.argmax(np.mean(np.abs(cir), axis=0)))
    cir = np.roll(cir, -lag, axis=1)
    say(f"direct path at lag {lag} (device reported {int(np.median(data['lag']))}; "
        "the device's figure includes its filter delay)")

    # The still room: the first phase whose name starts with "still" (else all).
    still_ids = [i for i, n in enumerate(names) if n.startswith("still")]
    still = label == still_ids[0] if still_ids else np.ones(len(frames), bool)
    if still.sum() < 10:
        still = np.zeros(len(frames), bool)
        still[: min(40, len(frames))] = True
    base = cir[still].mean(axis=0)
    noise = cir[still].var(axis=0) + 1e-12
    diffs = np.diff(cir, axis=0)
    ok_diff = gaps == 0  # only consecutive pings
    still_pairs = still[1:] & still[:-1] & ok_diff
    ping_noise = diffs[still_pairs].var(axis=0) + 1e-12 if still_pairs.sum() > 3 else noise * 2

    direct = np.abs(base[0])
    say(f"direct path amplitude {direct:.0f} (sample units)")

    # --- profile: echo level and still-room wobble over the whole period.
    env = np.abs(base)
    blocks = 40
    nb = FRAME // blocks
    block_peak = env[: nb * blocks].reshape(nb, blocks).max(axis=1)
    block_m = bin_to_m(np.arange(nb) * blocks + blocks / 2)
    block_ms = (np.arange(nb) * blocks + blocks / 2) / RATE * 1000
    # Decay of the room: fit the block peaks from 5 ms on (past the near
    # clutter) up to where they reach the floor.
    rel = db(block_peak**2 / direct**2)
    fit = (block_ms > 5) & (block_ms < 45)
    slope, icept = np.polyfit(block_ms[fit], rel[fit], 1)
    say()
    say("Room decay (echo peaks against delay, 5-45 ms after the ping):")
    say(f"  {slope:.2f} dB/ms -> RT60 ~ {-60 / slope / 1000:.2f} s" if slope < 0 else
        f"  no decay found (slope {slope:.2f} dB/ms): the profile is flat, i.e. noise or "
        "reverb from earlier pings dominates")
    say(f"  echoes at 5 ms: {icept + 5 * slope:.0f} dB; at 45 ms: {icept + 45 * slope:.0f} dB "
        "(re the direct path)")
    if slope < 0:
        # What the earlier pings leave in this frame: the tail extrapolated to
        # 50, 100, ... ms. Compare with a hand's echo, typically -35..-45 dB.
        alias = icept + slope * (50 + np.arange(0, 10) * 50)
        total = db(np.sum(10 ** (alias / 10)))
        say(f"  extrapolated tail from earlier pings (50 ms+): ~{total:.0f} dB re direct")

    wobble = db(noise / direct**2)
    fig, ax = plt.subplots(figsize=(11, 4.5))
    ax.plot(bin_to_m(np.arange(FRAME)), db(env**2 / direct**2), lw=0.6, label="still-room echoes")
    ax.plot(bin_to_m(np.arange(FRAME)), wobble, lw=0.6, label="still-room wobble (RMS)")
    ax.plot(block_m, rel, "k.", ms=3, label="echo peak per 40 bins")
    if slope < 0:
        ax.plot(block_m[fit], icept + slope * block_ms[fit], "r--", lw=1,
                label=f"decay fit, RT60 {-60 / slope / 1000:.2f} s")
    ax.axvline(bin_to_m(SHOWN_BINS), color="grey", ls=":", lw=1)
    ax.text(bin_to_m(SHOWN_BINS), 2, " device shows up to here", fontsize=8, va="top")
    ax.set_xlabel("distance (m)  [= delay x 343/2; the whole 50 ms period]")
    ax.set_ylabel("dB re direct path")
    ax.set_ylim(-110, 5)
    ax.set_xlim(0, bin_to_m(FRAME))
    sec = ax.secondary_xaxis("top", functions=(lambda m: (m - DIRECT_M / 2) / M_PER_BIN / RATE * 1000,
                                               lambda ms: ms / 1000 * RATE * M_PER_BIN + DIRECT_M / 2))
    sec.set_xlabel("delay after the direct path (ms)")
    ax.legend(fontsize=8, loc="upper right")
    ax.grid(alpha=0.3)
    fig.tight_layout()
    fig.savefig(os.path.join(out, "profile.png"), dpi=110)
    plt.close(fig)

    # --- waterfalls.
    max_bin = min(FRAME, int((args.max_m - DIRECT_M / 2) / M_PER_BIN))
    room = db((cir - base) ** 2 / noise)
    ping = np.full_like(room, np.nan)
    ping[1:] = db(diffs**2 / ping_noise)
    ping[1:][~ok_diff] = np.nan

    def waterfall(img, title, fname):
        fig, ax = plt.subplots(figsize=(11, 6))
        extent = [bin_to_m(0), bin_to_m(max_bin), t[-1], t[0]]
        im = ax.imshow(img[:, :max_bin], aspect="auto", extent=extent, cmap="inferno",
                       vmin=0, vmax=40, interpolation="nearest")
        fig.colorbar(im, ax=ax, label="change power over still-room noise (dB)")
        ax.axvline(bin_to_m(GATE), color="cyan", lw=0.6, ls=":")
        # Phase boundaries and names.
        for i in range(len(frames)):
            if i == 0 or label[i] != label[i - 1]:
                ax.axhline(t[i], color="white", lw=0.5, alpha=0.6)
                ax.text(args.max_m * 0.98, t[i] + 0.15, names[label[i]], color="white",
                        fontsize=8, ha="right", va="top")
        ax.set_xlabel("distance (m)")
        ax.set_ylabel("time (s)")
        ax.set_title(title)
        fig.tight_layout()
        fig.savefig(os.path.join(out, fname), dpi=110)
        plt.close(fig)

    waterfall(room, "Change against the still room", "waterfall_room.png")
    waterfall(ping, "Change since the previous ping", "waterfall_ping.png")

    # --- per phase: median change against distance, and where change starts.
    say()
    say("Per phase (frames; median room-change and ping-change over the shown range,")
    say("and the nearest distance where the median ping-change exceeds 6 dB):")
    fig, axes = plt.subplots(2, 1, figsize=(11, 7), sharex=True)
    dist = bin_to_m(np.arange(FRAME))
    smooth = np.ones(9) / 9
    for i, n in enumerate(names):
        sel = label == i
        if n.startswith("-") or sel.sum() < 5:
            continue
        r = np.convolve(np.median(room[sel], axis=0), smooth, "same")
        p_rows = ping[sel]
        p_rows = p_rows[~np.isnan(p_rows[:, 0])]
        p = np.convolve(np.median(p_rows, axis=0), smooth, "same") if len(p_rows) else r * 0
        axes[0].plot(dist[:max_bin], r[:max_bin], lw=0.8, label=n)
        axes[1].plot(dist[:max_bin], p[:max_bin], lw=0.8, label=n)
        above = np.nonzero(p[GATE:SHOWN_BINS] > 6)[0]
        first = f"{bin_to_m(GATE + above[0]):.2f} m" if len(above) else "none"
        far = p[SHOWN_BINS:].mean()
        say(f"  {n:12s} {sel.sum():4d}  room {np.median(r[GATE:SHOWN_BINS]):5.1f} dB  "
            f"ping {np.median(p[GATE:SHOWN_BINS]):5.1f} dB  beyond 2.5 m {far:5.1f} dB  "
            f"first ping-change {first}")
    for ax, what in zip(axes, ["against the still room", "since the previous ping"]):
        ax.set_ylabel(f"median change {what} (dB)")
        ax.axvline(bin_to_m(GATE), color="grey", lw=0.6, ls=":")
        ax.grid(alpha=0.3)
        ax.legend(fontsize=8, ncol=3)
    axes[1].set_xlabel("distance (m)")
    fig.tight_layout()
    fig.savefig(os.path.join(out, "phases.png"), dpi=110)
    plt.close(fig)

    with open(os.path.join(out, "summary.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    say()
    say(f"wrote {out}/: profile.png waterfall_room.png waterfall_ping.png phases.png summary.txt")


if __name__ == "__main__":
    main()
