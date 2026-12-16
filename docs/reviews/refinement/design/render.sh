#!/bin/sh
# Usage: sh render.sh /absolute/path/to/kern-ui /absolute/path/to/output
set -eu
here=$(CDPATH= cd -- "$(dirname "$0")" && pwd)
mkdir -p "$2"
for t in current graphite signal ivory; do
  for sec in 3.5 14.6 25 35.5 43 60.5; do
    if [ "$t" = current ]; then theme="$here/../../../../kern/ui/theme/default.theme"; else theme="$here/$t.theme"; fi
    "$1" --demo --theme "$theme" --at "$sec" --screenshot "$2/$t-$sec.png"
  done
done
