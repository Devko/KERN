#!/bin/sh
# Disposable stand-ins; no Force, update or audio processes are used.
set -eu
KERN=$(cd "$(dirname "$0")/../.." && pwd)
T=$(mktemp -d)
pid=
trap '[ -z "$pid" ] || kill -TERM "$pid" 2>/dev/null; rm -rf "$T"' EXIT
for scenario in ${*:-dead healthy restart notready engine-notready engine-restart stale-ui}; do
    d=$T/$scenario
    mkdir -p "$d"
    cat > "$d/kern-update" << 'EOF'
#!/bin/sh
[ "$1" != confirm ] || echo confirm >> "$KERN_DATA/confirmed"
EOF
    cat > "$d/kern-engine" << 'EOF'
#!/bin/sh
[ "$SCENARIO" = engine-notready ] || echo $$ > "$KERN_READY_FILE"
if { [ "$SCENARIO" = engine-restart ] || [ "$SCENARIO" = stale-ui ]; } && [ ! -f "$KERN_DATA/restarted" ]; then
    touch "$KERN_DATA/restarted"; sleep 2; exit 1
fi
exec sleep 60
EOF
    cat > "$d/kern-ui" << 'EOF'
#!/bin/sh
[ "$SCENARIO" != dead ] || exit 1
if [ "$SCENARIO" = stale-ui ]; then
    echo $$ > "$KERN_READY_FILE"   # obsolete UI cannot acknowledge the new engine
elif [ "$SCENARIO" != notready ]; then
    while [ ! -s "$KERN_ENGINE_READY_FILE" ]; do sleep 0.05; done
    echo "$$ $(cat "$KERN_ENGINE_READY_FILE")" > "$KERN_READY_FILE"
fi
if [ "$SCENARIO" = restart ] && [ ! -f "$KERN_DATA/restarted" ]; then
    touch "$KERN_DATA/restarted"; sleep 2; exit 1
fi
while :; do
    if [ "$SCENARIO" != notready ] && [ "$SCENARIO" != stale-ui ]; then
        echo "$$ $(cat "$KERN_ENGINE_READY_FILE" 2>/dev/null || true)" > "$KERN_READY_FILE"
    fi
    sleep 0.1
done
EOF
    chmod +x "$d"/kern-*
    SCENARIO=$scenario KERN_BIN=$d KERN_RUN_DIR=$d KERN_LOG_DIR=$d KERN_DATA=$d KERN_UPDATE_CONFIRM_S=3 sh "$KERN/launch/kern-launch.sh" force &
    pid=$!
    sleep 4
    if [ "$scenario" = stale-ui ]; then sleep 4; fi
    case $scenario in
        dead|notready|engine-notready|restart|engine-restart|stale-ui) test ! -f "$d/confirmed" ;;
    esac
    case $scenario in
        healthy|restart|engine-restart)
            i=0
            while [ ! -f "$d/confirmed" ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i + 1)); done
            test "$(wc -l < "$d/confirmed")" = 1 ;;
    esac
    kill -TERM "$pid"; wait "$pid" || true; pid=
    echo "trial health $scenario: PASS"
done
