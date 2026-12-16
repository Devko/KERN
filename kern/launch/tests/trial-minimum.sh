#!/bin/sh
# Virtual clock regression: a fractional first observation must still receive 30 full seconds.
set -eu
KERN=$(cd "$(dirname "$0")/../.." && pwd)
T=$(mktemp -d)
pid=
trap '[ -z "$pid" ] || kill -TERM "$pid" 2>/dev/null; [ -z "$pid" ] || wait "$pid" 2>/dev/null; rm -rf "$T"' EXIT
mkdir "$T/bin" "$T/mock"
echo 990 > "$T/clock"
export KERN_TEST_CLOCK=$T
cat > "$T/mock/cut" << 'EOF'
#!/bin/sh
for arg do
    if [ "$arg" = /proc/uptime ]; then
        echo $(($(cat "$KERN_TEST_CLOCK/clock") / 1000))
        exit 0
    fi
done
exec /usr/bin/cut "$@"
EOF
cat > "$T/mock/date" << 'EOF'
#!/bin/sh
if [ "$1" = +%s ]; then echo $(($(cat "$KERN_TEST_CLOCK/clock") / 1000)); else exec /bin/date "$@"; fi
EOF
cat > "$T/mock/sleep" << 'EOF'
#!/bin/sh
[ "$1" = 1 ] || exec /bin/sleep "$@"
if [ ! -f "$KERN_TEST_CLOCK/started" ]; then
    tries=0
    while [ ! -f "$KERN_TEST_CLOCK/ui-up" ]; do
        tries=$((tries + 1)); [ "$tries" -lt 1000 ] || exit 1
        /bin/sleep 0.001
    done
    # Readiness appears immediately before the first observation at fractional second .991.
    echo $(($(cat "$KERN_TEST_CLOCK/clock") + 1000)) > "$KERN_TEST_CLOCK/ready-ms"
    touch "$KERN_TEST_CLOCK/started"
fi
echo $(($(cat "$KERN_TEST_CLOCK/clock") + 1001)) > "$KERN_TEST_CLOCK/next"
mv "$KERN_TEST_CLOCK/next" "$KERN_TEST_CLOCK/clock"
/bin/sleep 0.001
EOF
cat > "$T/bin/kern-engine" << 'EOF'
#!/bin/sh
echo $$ > "$KERN_READY_FILE"
exec /bin/sleep 60
EOF
cat > "$T/bin/kern-ui" << 'EOF'
#!/bin/sh
while [ ! -s "$KERN_ENGINE_READY_FILE" ]; do /bin/sleep 0.001; done
echo "$$ $(cat "$KERN_ENGINE_READY_FILE")" > "$KERN_READY_FILE"
touch "$KERN_TEST_CLOCK/ui-up"
exec /bin/sleep 60
EOF
cat > "$T/bin/kern-update" << 'EOF'
#!/bin/sh
[ "$1" != confirm ] || cp "$KERN_TEST_CLOCK/clock" "$KERN_TEST_CLOCK/confirmed-ms"
EOF
chmod +x "$T/mock/"* "$T/bin/"*
PATH="$T/mock:$PATH" KERN_BIN="$T/bin" KERN_RUN_DIR="$T" KERN_DATA="$T" KERN_LOG_DIR="$T" \
    KERN_UPDATE_CONFIRM_S=30 sh "$KERN/launch/kern-launch.sh" force &
pid=$!
tries=0
while [ ! -f "$T/confirmed-ms" ]; do
    tries=$((tries + 1)); [ "$tries" -lt 500 ] || { cat "$T/kern.log"; exit 1; }
    /bin/sleep 0.01
done
elapsed=$(($(cat "$T/confirmed-ms") - $(cat "$T/ready-ms")))
[ "$elapsed" -ge 30000 ] || { echo "trial confirmed after only $elapsed ms"; exit 1; }
echo "trial minimum interval: PASS ($elapsed ms)"
