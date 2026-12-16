#!/bin/sh
# Must not attempt a connection to determine capabilities.
set -eu
features=$("$1" features)
case "$features" in tls=0|tls=1) ;; *) echo "invalid features: $features"; exit 1 ;; esac
[ "${2:-$features}" = "$features" ]
echo "compiled features: $features"
