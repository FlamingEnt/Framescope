#!/usr/bin/env sh
# SPDX-License-Identifier: Apache-2.0
# Run with a working OpenGL display, or SDL_VIDEODRIVER=offscreen and Mesa EGL.
set -eu
if [ "$#" -ne 1 ]; then
    echo "usage: $0 <framescope_viewer executable>" >&2
    exit 2
fi
"$1" --help | grep -F -- '--smoke'
"$1" --port 0 --smoke
