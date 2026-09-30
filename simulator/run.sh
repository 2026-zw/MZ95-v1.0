#!/bin/bash
set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
BUILD_DIR="$SCRIPT_DIR/build"

# Check SDL2
if ! pkg-config --exists sdl2 2>/dev/null; then
	echo "Error: SDL2 not found. Install with:"
	echo "  Ubuntu/Debian: sudo apt install libsdl2-dev"
	echo "  Arch:          sudo pacman -S sdl2"
	echo "  Fedora:        sudo dnf install SDL2-devel"
	echo "  macOS:         brew install sdl2"
	exit 1
fi

# Build
mkdir -p "$BUILD_DIR"
cmake -S "$SCRIPT_DIR" -B "$BUILD_DIR" >/dev/null
cmake --build "$BUILD_DIR" -j"$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)"

# Run (force X11 driver for compatibility with Wayland desktops)
exec env SDL_VIDEODRIVER=x11 "$BUILD_DIR/simulator"
