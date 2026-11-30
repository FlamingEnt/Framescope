#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Launch an actual viewer and connect the real multithreaded demo."""
import queue
import subprocess
import sys
import threading


def main():
    args = sys.argv[1:]
    gpu = bool(args and args[0] == "--gpu")
    if gpu:
        args.pop(0)
    if len(args) != 2:
        raise SystemExit("usage: gui_capture.py [--gpu] <viewer> <producer>")
    viewer, demo = args
    mode = "--smoke-gpu-capture" if gpu else "--smoke-capture"
    success = "FrameScope GPU capture smoke passed" if gpu else "FrameScope capture smoke passed"
    with subprocess.Popen(
        [viewer, "--port", "0", mode],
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
            cmd = [demo, "--port", str(port)]
            if not gpu:
                cmd += ["--frames", "40"]
            subprocess.run(cmd, check=True, timeout=12)
            result = proc.wait(timeout=12)
            printed_capture = False
            while (line := lines.get(timeout=3)) is not None:
                print(line, end="")
                printed_capture |= line.startswith(success)
            if result != 0 or not printed_capture:
                raise RuntimeError(f"Viewer did not render captured demo data (code {result})")
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait()
            reader.join(timeout=2)


if __name__ == "__main__":
    main()
