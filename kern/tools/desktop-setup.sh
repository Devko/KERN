#!/bin/sh
# One-time setup and build of the KERN desktop simulator in WSL2 (Ubuntu 24.04) or on Linux.
# Safe to run again: each step is skipped when it is already done. Details: kern/DESKTOP.md.
#
#   sh tools/desktop-setup.sh          packages (asks for your sudo password), SDL3, build, test samples
#   sh tools/desktop-setup.sh --no-apt everything but the packages
#
# Then: make run
set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
KERN=$(cd "$HERE/.." && pwd)
SDL3_PREFIX=${SDL3_PREFIX:-$HOME/ws/deps/sdl3-desktop}

# The packages of tools/README.md "Desktop in WSL2". libxtst-dev: SDL3's X11 backend needs XTest.
PKGS="build-essential g++ make cmake ninja-build pkg-config git curl python3
libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxtst-dev libxkbcommon-dev
libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libgles-dev libgl-dev libdrm-dev libgbm-dev
libpulse-dev libasound2-dev"

step() { printf '\n== %s\n' "$*"; }

if [ "${1:-}" != --no-apt ]; then
	missing=
	for p in $PKGS; do
		dpkg-query -W -f='${Status}' "$p" 2>/dev/null | grep -q "install ok installed" || missing="$missing $p"
	done
	if [ -n "$missing" ]; then
		step "installing packages:$missing"
		sudo apt-get update
		# shellcheck disable=SC2086
		sudo apt-get install -y $missing
	else
		step "packages: all there"
	fi
fi

gv=$(g++ -dumpversion | cut -d. -f1)
if [ "$gv" -lt 12 ]; then
	echo "g++ $gv is too old for KERN (C++20; GCC 12 or newer). Use Ubuntu 24.04 in WSL:" >&2
	echo "  in PowerShell: wsl --install -d Ubuntu-24.04" >&2
	exit 1
fi

if [ -f "$SDL3_PREFIX/lib/libSDL3.so" ]; then
	step "SDL3: already in $SDL3_PREFIX"
else
	step "SDL3: building into $SDL3_PREFIX (about a minute)"
	PREFIX=$SDL3_PREFIX sh "$HERE/build-sdl3-desktop.sh"
fi

step "building KERN (build/desktop-gcc)"
make -C "$KERN" -j"$(nproc)" SDL3_PREFIX="$SDL3_PREFIX"

SAMPLES=$HOME/.kern/Samples
if [ -d "$SAMPLES/KERN Test Kit" ]; then
	step "test samples: already in $SAMPLES"
else
	step "test samples: writing synthesized WAVs into $SAMPLES (for the SAMPLER)"
	python3 "$HERE/make-test-samples.py"
fi

if [ -n "${WSL_DISTRO_NAME:-}" ] && [ ! -e /mnt/wslg ]; then
	echo
	echo "warning: no /mnt/wslg: this WSL has no WSLg, so no windows and no sound."
	echo "  in PowerShell: wsl --update, then wsl --shutdown, and open Ubuntu again"
fi

cat <<EOF

Done. Start KERN with:

  cd $KERN && make run

One window opens: the touchscreen on the left, the Force panel on the right. Ctrl+Esc or closing
the window quits. Keys and mouse: kern/DESKTOP.md, and the legend under the touchscreen.
EOF
