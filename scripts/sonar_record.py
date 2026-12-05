#!/usr/bin/env python3
"""Record raw sonar frames from a Cardputer over USB, with guided movements.

On the device: open "sonar" and press "r" to start streaming. The firmware
then sends every received 50 ms frame (2,400 samples) as one line (see
stream_sonar() in firmware/main/main.cpp). This script saves the frames, and
tags each with the movement you were asked to make at the time, into a .npz
file for scripts/sonar_analyze.py.

  make sonar-record NAME=desk          # guided: still, hand at 40 cm, wave, push in
  make sonar-record NAME=free ARGS=--free   # until Ctrl-C; Enter adds a mark

Opening the port normally resets the board (macOS toggles DTR/RTS), so the
port is opened with both held low.
"""

import argparse
import base64
import glob
import os
import select
import sys
import time

import numpy as np
import serial

# (label, seconds, what to do). Labels starting with "-" are transitions:
# you are moving into position, and the analysis leaves them out.
GUIDED = [
    ("still", 5, "Sit still, hands in your lap. Don't talk."),
    ("-raise", 3, "Raise one hand and hold it ~40 cm in front of the Cardputer."),
    ("hand40_hold", 4, "Hold the hand still at ~40 cm."),
    ("hand40_wave", 5, "Wiggle the fingers / wave gently, staying at ~40 cm."),
    ("-lower", 3, "Lower the hand to your lap."),
    ("still2", 4, "Sit still again."),
    ("-reach", 3, "Reach out: hand at arm's length (~70-80 cm), held still."),
    ("push_in", 5, "Slowly move the hand straight towards the Cardputer, stop at ~20 cm."),
    ("-lower2", 3, "Lower the hand to your lap."),
    ("still3", 4, "Sit still."),
]


def find_port():
    ports = sorted(glob.glob("/dev/cu.usbmodem*") + glob.glob("/dev/ttyACM*"))
    if not ports:
        sys.exit("No device found; plug in the Cardputer or pass --port")
    return ports[0]


def open_port(path):
    port = serial.Serial()
    port.port = path
    port.baudrate = 115200  # ignored by USB CDC
    port.timeout = 0.2
    port.dtr = False  # before open(): don't reset the board
    port.rts = False
    port.open()
    return port


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("name", help="recording name (out/sonar/<name>.npz)")
    ap.add_argument("--port", default=None)
    ap.add_argument("--free", action="store_true", help="no guide: record until Ctrl-C")
    ap.add_argument("--out-dir", default="out/sonar")
    args = ap.parse_args()

    os.makedirs(args.out_dir, exist_ok=True)
    out_path = os.path.join(args.out_dir, args.name + ".npz")
    port = open_port(args.port or find_port())
    print(f"Listening on {port.port}.")
    print('On the Cardputer: type "sonar" + Enter, wait for the echo plot, then press "r".')
    print("Put the Cardputer on a table, speaker and mic facing you, ~40-80 cm away.\n")

    frames, seqs, lags, bands, vols, gains, times, labels = [], [], [], [], [], [], [], []
    phase_names = [p[0] for p in GUIDED] if not args.free else ["free"]
    t0 = None
    phase = -1
    mark = 0
    buf = b""
    try:
        while True:
            chunk = port.read(65536)
            now = time.monotonic()
            if args.free and t0 is not None and select.select([sys.stdin], [], [], 0)[0]:
                sys.stdin.readline()
                mark += 1
                phase_names.append(f"mark{mark}")
                print(f"  mark {mark} at {now - t0:.1f} s")
            buf += chunk
            *lines, buf = buf.split(b"\n")
            for raw in lines:
                line = raw.decode("ascii", "replace").strip()
                if line.startswith("SONAR_REC_END"):
                    raise KeyboardInterrupt
                if line.startswith("SONAR_REC_BEGIN"):
                    print("Recording started on the device.")
                    continue
                if not line.startswith("SR "):
                    if "sonar" in line and "score=" in line:
                        print("  device:", line[line.find("sonar") :][:110])
                    continue
                parts = line.split(" ")
                if len(parts) != 7:
                    continue
                try:
                    samples = np.frombuffer(base64.b64decode(parts[6]), dtype="<i2")
                except ValueError:
                    continue
                if samples.size != 2400:
                    continue
                if t0 is None:
                    t0 = now
                    print("Got the first frame.\n")
                    if args.free:
                        print("Recording. Press Enter to add a mark, Ctrl-C (or r) to stop.")
                elapsed = now - t0
                if args.free:
                    label = len(phase_names) - 1 if mark else 0
                else:
                    edge, label = 0.0, len(GUIDED)
                    for i, (_, secs, _) in enumerate(GUIDED):
                        if elapsed < edge + secs:
                            label = i
                            break
                        edge += secs
                    if label == len(GUIDED):
                        raise KeyboardInterrupt  # protocol done
                    if label != phase:
                        phase = label
                        name, secs, what = GUIDED[label]
                        tag = "  (moving into position)" if name.startswith("-") else ""
                        print(f"[{elapsed:5.1f}s] {what}  ({secs} s){tag}")
                frames.append(samples)
                seqs.append(int(parts[1]))
                lags.append(int(parts[2]))
                bands.append(int(parts[3]))
                vols.append(int(parts[4]))
                gains.append(int(parts[5]))
                times.append(elapsed)
                labels.append(label)
    except KeyboardInterrupt:
        pass
    finally:
        port.close()

    if not frames:
        sys.exit("No frames received. Is the sonar screen open, and did you press r?")
    seqs = np.array(seqs)
    gaps = int(np.sum(np.diff(seqs) - 1)) if len(seqs) > 1 else 0
    np.savez_compressed(
        out_path,
        frames=np.stack(frames),
        seq=seqs,
        lag=np.array(lags),
        band=np.array(bands),
        volume=np.array(vols),
        gain=np.array(gains),
        t=np.array(times),
        label=np.array(labels),
        phase_names=np.array(phase_names),
    )
    print(f"\nSaved {len(frames)} frames ({len(frames) / 20:.1f} s) to {out_path}")
    print(f"Missed frames: {gaps}" + ("  (the analysis allows for them)" if gaps else ""))
    print("Press r on the Cardputer to stop streaming, if it still shows REC.")
    print(f"Next: make sonar-analyze NAME={args.name}")


if __name__ == "__main__":
    main()
