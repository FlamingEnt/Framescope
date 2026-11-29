#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Launch an actual viewer and connect the real multithreaded demo."""
import queue
import subprocess
import sys
import threading


def main():
    if len(sys.argv) != 3:
        raise SystemExit("usage: gui_capture.py <viewer> <demo>")
    viewer, demo = sys.argv[1:]
    with subprocess.Popen(
        [viewer, "--port", "0", "--smoke-capture"],
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
    ) as proc:
        lines = queue.Queue()

        def read_output():
            for line in proc.stdout:
                lines.put(line)
            lines.put(None)

        reader = threading.Thread(target=read_output, daemon=True)
        reader.start()
        try:
            while True:
                line = lines.get(timeout=15)
                if line is None:
                    raise RuntimeError("Viewer exited before reporting its smoke-test port")
                print(line, end="")
                if line.startswith("FrameScope listening: "):
                    port = int(line.split(":", 1)[1].strip())
                    break
            subprocess.run([demo, "--port", str(port), "--frames", "40"], check=True, timeout=12)
            result = proc.wait(timeout=12)
            printed_capture = False
            while (line := lines.get(timeout=3)) is not None:
                print(line, end="")
                printed_capture |= line.startswith("FrameScope capture smoke passed")
            if result != 0 or not printed_capture:
                raise RuntimeError(f"Viewer did not render captured demo data (code {result})")
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait()
            reader.join(timeout=2)


if __name__ == "__main__":
    main()
