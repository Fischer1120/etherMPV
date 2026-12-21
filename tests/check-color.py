"""Compare the seven SMPTE HD bar interiors or verify a 10-step PQ ramp."""
import argparse
from PIL import Image, ImageStat


def samples(path, count):
    with Image.open(path) as source:
        image = source.convert("RGB")
    w, h = image.size
    if w < 320 or h < 180:
        raise ValueError("Expected at least a 320 x 180 frame")
    values = []
    for i in range(count):
        u = (i + 0.5) / count
        if count == 7:
            u = 0.125 + 0.75 * u
        x, y = int(w * u), int(h * 0.34)
        patch = image.crop((x - 8, y - 8, x + 8, y + 8))
        values.append(tuple(map(round, ImageStat.Stat(patch).mean)))
    return values


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture")
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--reference", help="FFmpeg RGB reference for SMPTE HD bars")
    mode.add_argument("--pq", action="store_true", help="Ten increasing neutral patches")
    args = parser.parse_args()
    if args.pq:
        steps = samples(args.capture, 10)
        print("SDR values", steps)
        if any(max(rgb) - min(rgb) > 2 for rgb in steps):
            raise SystemExit("Unexpected tint")
        if any(a[1] >= b[1] for a, b in zip(steps, steps[1:])):
            raise SystemExit("Non-increasing steps")
    else:
        actual = samples(args.capture, 7)
        expected = samples(args.reference, 7)
        error = max(abs(c - d) for a, b in zip(actual, expected) for c, d in zip(a, b))
        print("RGB", actual, "max channel delta", error)
        if error > 3:
            raise SystemExit("Check the conversion or color profile")


if __name__ == "__main__":
    main()
