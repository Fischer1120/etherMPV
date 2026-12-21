"""Check playback progress and visible video on a solid red CI clip."""
from pathlib import Path
import re
import subprocess
import sys


def check(log_path, captures):
    log = log_path.read_text(errors="replace")
    print(log, flush=True)
    times = [float(t) for t in re.findall(r'sample ([0-9.]+) "gpu(?:-next)?"', log)]
    if len(times) < 2 or max(times) - min(times) < 1:
        raise RuntimeError("Playback did not advance by one second")
    for i in range(3):
        path = captures / f"{i}.png"
        # Sample inside the video area even when a settings pane is visible.
        pixel = subprocess.check_output([
            "ffmpeg", "-v", "error", "-i", str(path), "-vf",
            "crop=16:16:iw/4:ih/2,scale=1:1,format=rgb24", "-frames:v", "1",
            "-f", "rawvideo", "-",
        ])
        r, g, b = pixel
        print(path.name, "RGB", r, g, b)
        if r < 120 or r < max(g, b) + 60:
            raise RuntimeError(f"Red video not visible in {path.name}")


if __name__ == "__main__":
    check(Path(sys.argv[1]), Path(sys.argv[2]))
