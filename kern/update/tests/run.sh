#!/bin/sh
# The card updater's tests (docs/concept/54-online-update.md): kern-sign, kern-fetch, release.sh,
# kern-update, and the swap / rollback logic kern-launch drives. Host only, no device, no real network:
# a loopback web server (plain, and TLS when kern-fetch has Mbed TLS).
#
#   sh update/tests/run.sh [BINDIR]      BINDIR holds kern-sign and kern-fetch (default build/host)
#   BUSYBOX_APPLETS=/dir sh update/tests/run.sh   run kern-update under BusyBox ash with BusyBox's tar, sed, find,
#                                        df ... as on the Force: /dir holds a symlink to busybox for every applet
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
UPD=$(cd "$HERE/.." && pwd)
KERN=$(cd "$UPD/.." && pwd)
BIN=${1:-$KERN/build/host}
SIGN=$BIN/kern-sign
FETCH=$BIN/kern-fetch
T=$(mktemp -d)
PIDS=
trap 'for p in $PIDS; do kill $p 2>/dev/null; done; rm -rf "$T"' EXIT
# kern-update's shell: the host's sh, or BusyBox ash with only BusyBox's applets first on PATH (the Force's userland).
USH=sh
[ -z "${BUSYBOX_APPLETS:-}" ] || USH="env PATH=$BUSYBOX_APPLETS:/usr/bin:/bin busybox sh"
PASS=0 FAILS=0
ok() { PASS=$((PASS + 1)); }
bad() { FAILS=$((FAILS + 1)); echo "FAIL: $*"; }
check() { if eval "$2"; then ok; else bad "$1"; fi; }   # name, condition
wait_for() {   # bounded polling, up to 15 s, for asynchronous launcher transitions
	tries=0
	until eval "$1"; do
		tries=$((tries + 1)); [ "$tries" -lt 150 ] || return 1
		sleep 0.1
	done
}
state() { sed -n 's/^state=//p' "$1/KERN-DATA/update/state" 2>/dev/null; }
msg() { sed -n 's/^msg=//p' "$1/KERN-DATA/update/state" 2>/dev/null; }

[ -x "$SIGN" ] && [ -x "$FETCH" ] || { echo "run make update-tools first ($BIN)"; exit 1; }
TLS=$("$FETCH" features | sed -n 's/^tls=//p')
case "$TLS" in 0|1) ;; *) echo "kern-fetch features failed"; exit 1 ;; esac
check "compiled TLS capability is explicit" 'sh "$HERE/features.sh" "$FETCH" "tls=$TLS"'

# ---------------------------------------------------------------- keys, signatures, the manifest

"$SIGN" keygen "$T/a.key" "$T/a.pub" > /dev/null; "$SIGN" keygen "$T/b.key" "$T/b.pub" > /dev/null
check "keygen refuses to overwrite a key" '! "$SIGN" keygen "$T/a.key" "$T/x.pub" 2>/dev/null'
check "key file is private" '[ "$(stat -c %a "$T/a.key")" = 600 ]'
check "pub matches the key file" '[ "$("$SIGN" pub "$T/a.key")" = "$(tr -d "\n" < "$T/a.pub")" ]'
cat > "$T/m.json" << 'EOM'
{"format": 1, "product": "kern", "seq": 7, "version": "0.7.0", "notes": "line \"one\"\nline two é", "size": 12}
EOM
"$SIGN" sign "$T/a.key" "$T/m.json" "$T/m.sig"
check "good signature verifies" '"$FETCH" verify "$T/a.pub" "$T/m.json" "$T/m.sig"'
check "another key is refused" '! "$FETCH" verify "$T/b.pub" "$T/m.json" "$T/m.sig" 2>/dev/null'
sed 's/"seq": 7/"seq": 8/' "$T/m.json" > "$T/m2.json"
check "a changed manifest is refused" '! "$FETCH" verify "$T/a.pub" "$T/m2.json" "$T/m.sig" 2>/dev/null'
check "kern-sign verify agrees" '"$SIGN" verify "$T/a.pub" "$T/m.json" "$T/m.sig" > /dev/null'
check "field: number" '[ "$("$FETCH" field "$T/m.json" seq)" = 7 ]'
check "field: escapes" '[ "$("$FETCH" field "$T/m.json" notes | head -n 1)" = "line \"one\"" ]'
check "field: absent key exits 1" '"$FETCH" field "$T/m.json" nope; [ $? = 1 ]'
printf '{"a": 1, "a": 2}' > "$T/dup.json"
check "duplicate keys are refused" '! "$SIGN" sign "$T/a.key" "$T/dup.json" "$T/d.sig" 2>/dev/null'
printf '{"a": {"b": 1}}' > "$T/nest.json"
check "nested objects are refused" '! "$SIGN" sign "$T/a.key" "$T/nest.json" "$T/d.sig" 2>/dev/null'
printf '{"a": 1} x' > "$T/tail.json"
check "text after the object is refused" '! "$SIGN" sign "$T/a.key" "$T/tail.json" "$T/d.sig" 2>/dev/null'
# Interop: an independent Ed25519 (python cryptography) checks KERN's signature, domain prefix included.
if python3 -c "import cryptography" 2>/dev/null; then
	python3 -I - "$T/a.pub" "$T/m.json" "$T/m.sig" << 'PY' && ok || bad "an independent Ed25519 verifier rejects kern-sign's signature"
import sys
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PublicKey
pub, man, sig = (open(p, "rb").read() for p in sys.argv[1:4])
Ed25519PublicKey.from_public_bytes(bytes.fromhex(pub.decode().strip())).verify(bytes.fromhex(sig.decode().strip()), b"kern-release-v1\n" + man)
PY
fi

# ---------------------------------------------------------------- a fake card, a release, a server

mkcard() {   # DIR SEQ(release number of the build on it; 0 = a dev build) PUBKEYFILE
	d=$1
	rm -rf "$d"; mkdir -p "$d/KERN/bin" "$d/KERN/install" "$d/KERN/share/update" "$d/KERN-DATA"
	cp "$UPD/kern-update.sh" "$d/KERN/bin/kern-update"; cp "$FETCH" "$d/KERN/bin/kern-fetch"
	for b in kern-launch kern-engine kern-ui; do printf '#!/bin/sh\necho %s\n' "$b" > "$d/KERN/bin/$b"; done
	echo "abcd1234 gcc 2026-12-14T10:00Z" > "$d/KERN/kern.id"
	echo 1 > "$d/KERN/install/STARTER_ABI"
	cp "$3" "$d/KERN/share/update/release.pub"
	cp "$UPD/roots.pem" "$d/KERN/share/update/roots.pem"
	echo "http://localhost:18081" > "$d/KERN/install/update-url"
	[ "$2" = 0 ] || printf 'seq=%s\nversion=%s\n' "$2" "0.$2.0" > "$d/KERN/install/RELEASE"
}
release() {   # CARD SEQ VERSION OUTDIR [extra release.sh args]
	c=$1; s=$2; v=$3; o=$4; shift 4
	sh "$UPD/release.sh" --card "$c" --key "$T/a.key" --seq "$s" --version "$v" --out "$o" --notes "release $v" "$@" > "$T/release.log" 2>&1 || { cat "$T/release.log"; return 1; }
}
mkcard "$T/build1" 0 "$T/a.pub"
sed -i 's/^abcd1234/ffff0001/' "$T/build1/KERN/kern.id"; echo "NEW BUILD 1" > "$T/build1/KERN/bin/kern-ui"
check "release.sh makes a release" 'release "$T/build1" 1 0.1.0 "$T/out"'
check "release folder holds manifest, signature and archive" '[ -f "$T/out/stable/manifest.json" ] && [ -f "$T/out/stable/manifest.json.sig" ] && [ -f "$T/out/stable/kern-1.tar" ]'
check "a release number is used once" '! release "$T/build1" 1 0.1.0 "$T/out" 2>/dev/null'
mkcard "$T/wrongkey" 0 "$T/b.pub"
check "release.sh refuses a build whose release.pub is not the key's" '! release "$T/wrongkey" 9 0.9.0 "$T/out2" 2>/dev/null'
check "the manifest says what it should" '[ "$("$FETCH" field "$T/out/stable/manifest.json" seq)" = 1 ] && [ "$("$FETCH" field "$T/out/stable/manifest.json" starter_abi)" = 1 ]'
check "the archive's size and hash are the manifest's" 'set -- $("$FETCH" sha512 "$T/out/stable/kern-1.tar"); [ "$1" = "$("$FETCH" field "$T/out/stable/manifest.json" sha512)" ] && [ "$2" = "$("$FETCH" field "$T/out/stable/manifest.json" size)" ]'

PORT=18081
python3 "$HERE/serve.py" "$T/out" $PORT 2>/dev/null & PIDS="$PIDS $!"
python3 "$HERE/serve.py" "$T/out" 18082 2>/dev/null & PIDS="$PIDS $!"
sleep 1

# ---------------------------------------------------------------- kern-fetch over http

echo '{"a":1}' > "$T/out/plain.json"
check "get over http" '"$FETCH" get http://localhost:$PORT/plain.json "$T/g1" && [ "$(cat "$T/g1")" = "{\"a\":1}" ]'
check "get follows a redirect" '"$FETCH" get http://localhost:$PORT/redir "$T/g2" && cmp -s "$T/g2" "$T/out/stable/manifest.json"'
check "get reads a chunked body" '"$FETCH" get http://localhost:$PORT/chunk "$T/g3" && [ "$(cat "$T/g3")" = "hello chunked world" ]'
check "get: 404 fails" '! "$FETCH" get http://localhost:$PORT/nothing "$T/g4" 2>/dev/null && [ ! -e "$T/g4" ]'
check "get: --max-bytes is honoured" '! "$FETCH" get http://localhost:$PORT/stable/kern-1.tar "$T/g5" --max-bytes 100 2>/dev/null && [ ! -e "$T/g5" ] && [ ! -e "$T/g5.part" ]'
check "get: a wrong SHA-512 deletes the download and exits 4" '"$FETCH" get http://localhost:$PORT/plain.json "$T/g6" --sha512 $(printf 0%.0s $(seq 128)) 2>/dev/null; [ $? = 4 ] && [ ! -e "$T/g6" ] && [ ! -e "$T/g6.part" ]'
check "get: a wrong size exits 4" '"$FETCH" get http://localhost:$PORT/plain.json "$T/g7" --size 3 2>/dev/null; [ $? = 4 ]'
check "get: nothing listening fails" '! "$FETCH" get http://localhost:1/x "$T/g8" --timeout 2 2>/dev/null'
check "get: userinfo in a URL is refused" '! "$FETCH" get http://a@localhost:$PORT/plain.json "$T/g9" 2>/dev/null'

# ---------------------------------------------------------------- https

if [ $TLS = 1 ] && command -v openssl > /dev/null; then
	cd "$T" || exit 1
	openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes -keyout ca.key -out ca.pem -days 30 -subj "/CN=KERN Test CA" \
		-addext "basicConstraints=critical,CA:TRUE" -addext "keyUsage=critical,keyCertSign,cRLSign" > /dev/null 2>&1
	openssl req -newkey rsa:2048 -nodes -keyout srv.key -out srv.csr -subj "/CN=localhost" > /dev/null 2>&1
	printf 'subjectAltName=DNS:localhost\nbasicConstraints=CA:FALSE\nkeyUsage=digitalSignature,keyEncipherment\nextendedKeyUsage=serverAuth\n' > ext.cnf
	openssl x509 -req -in srv.csr -CA ca.pem -CAkey ca.key -CAcreateserial -out srv.pem -days 30 -extfile ext.cnf > /dev/null 2>&1
	openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes -keyout o.key -out other.pem -days 30 -subj "/CN=Other CA" \
		-addext "basicConstraints=critical,CA:TRUE" > /dev/null 2>&1
	cat "$UPD/roots.pem" ca.pem > roots+ca.pem
	python3 "$HERE/serve.py" "$T/out" 18443 "$T/srv.pem" "$T/srv.key" 2>/dev/null & PIDS="$PIDS $!"
	python3 "$HERE/serve.py" "$T/out" 18444 "$T/srv.pem" "$T/srv.key" 1.3 2>/dev/null & PIDS="$PIDS $!"
	python3 "$HERE/serve.py" "$T/out" 18445 "$T/srv.pem" "$T/srv.key" 1.1 2>/dev/null & PIDS="$PIDS $!"
	# A server certificate that expired yesterday, signed by the same test CA (python's cryptography module).
	python3 -I - "$T" << 'PYX'
import sys, datetime
from cryptography import x509
from cryptography.x509.oid import NameOID
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
t = sys.argv[1]
ca = x509.load_pem_x509_certificate(open(t + "/ca.pem", "rb").read())
cak = serialization.load_pem_private_key(open(t + "/ca.key", "rb").read(), None)
k = ec.generate_private_key(ec.SECP256R1())
now = datetime.datetime.now(datetime.timezone.utc)
c = (x509.CertificateBuilder().subject_name(x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "localhost")]))
     .issuer_name(ca.subject).public_key(k.public_key()).serial_number(x509.random_serial_number())
     .not_valid_before(now - datetime.timedelta(days=30)).not_valid_after(now - datetime.timedelta(days=1))
     .add_extension(x509.SubjectAlternativeName([x509.DNSName("localhost")]), False).sign(cak, hashes.SHA256()))
open(t + "/exp.pem", "wb").write(c.public_bytes(serialization.Encoding.PEM))
open(t + "/exp.key", "wb").write(k.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8, serialization.NoEncryption()))
PYX
	python3 "$HERE/serve.py" "$T/out" 18446 "$T/exp.pem" "$T/exp.key" 2>/dev/null & PIDS="$PIDS $!"
	sleep 1
	check "https: a server signed by a trusted root" '"$FETCH" get https://localhost:18443/stable/manifest.json "$T/h1" --ca "$T/ca.pem" && cmp -s "$T/h1" "$T/out/stable/manifest.json"'
	check "https: roots.pem (the shipped roots) loads and a bundle with another root works" '"$FETCH" get https://localhost:18443/stable/manifest.json "$T/h2" --ca "$T/roots+ca.pem"'
	check "https: an untrusted server is refused" '! "$FETCH" get https://localhost:18443/stable/manifest.json "$T/h3" --ca "$T/other.pem" 2>/dev/null && [ ! -e "$T/h3" ]'
	check "https: the shipped roots do not trust the test CA" '! "$FETCH" get https://localhost:18443/stable/manifest.json "$T/h4" --ca "$UPD/roots.pem" 2>/dev/null'
	check "https: no --ca means no trust" '! "$FETCH" get https://localhost:18443/stable/manifest.json "$T/h5" 2>/dev/null'
	check "https: a name that is not in the certificate is refused" '! "$FETCH" get https://127.0.0.1:18443/stable/manifest.json "$T/h6" --ca "$T/ca.pem" 2>/dev/null'
	check "https: TLS 1.3 works" '"$FETCH" get https://localhost:18444/stable/manifest.json "$T/h8" --ca "$T/ca.pem" && cmp -s "$T/h8" "$T/out/stable/manifest.json"'
	check "https: a server that offers TLS 1.1 at most is refused" '! "$FETCH" get https://localhost:18445/stable/manifest.json "$T/h9" --ca "$T/ca.pem" 2>/dev/null'
	check "https: an expired certificate is refused, and says so" '"$FETCH" get https://localhost:18446/stable/manifest.json "$T/h10" --ca "$T/ca.pem" 2>&1 | grep -q "expired"'
	check "https: a body that arrives over TLS 1.3 keeps its size and hash check" '"$FETCH" get https://localhost:18444/stable/$(sed -n "s/.*\"archive\": *\"\([^\"]*\)\".*/\1/p" "$T/out/stable/manifest.json") "$T/h11" --ca "$T/ca.pem" --size "$("$FETCH" field "$T/out/stable/manifest.json" size)" --sha512 "$("$FETCH" field "$T/out/stable/manifest.json" sha512)"'
	check "http: a missing CA file is an error" '! "$FETCH" get http://localhost:$PORT/plain.json "$T/h7" --ca "$T/none.pem" 2>/dev/null'
else
	echo "  (https tests skipped: kern-fetch has no TLS or openssl is missing)"
fi

# ---------------------------------------------------------------- kern-update: check, stage, apply, swap

card() { echo "$T/card"; }
fresh() {   # a card running release $1
	mkcard "$T/card" "$1" "$T/a.pub"
	echo "http://localhost:$PORT" > "$T/card/KERN/install/update-url"
}
upd() { (cd "$T/card/KERN/bin" && KERN_FW=20261106132031 $USH ./kern-update "$@" > "$T/upd.out" 2>&1); }

fresh 0
upd check
check "check: a dev build (no RELEASE file) is offered release 1" '[ "$(state "$T/card")" = AVAILABLE ]'
fresh 1
upd check
check "check: the same release is up to date" '[ "$(state "$T/card")" = UP_TO_DATE ]'
fresh 0
echo "http://localhost:1" > "$T/card/KERN/install/update-url"
upd check
check "check: no server reachable is NETWORK" '[ "$(state "$T/card")" = FAILED ] && [ "$(msg "$T/card")" = NETWORK ]'
fresh 0
rm "$T/card/KERN/share/update/release.pub"
upd check
check "check: a card without a release key says NO KEY" '[ "$(msg "$T/card")" = "NO KEY" ]'
fresh 0
cp "$T/b.pub" "$T/card/KERN/share/update/release.pub"
upd check
check "check: a release signed by another key is SIGNATURE" '[ "$(msg "$T/card")" = SIGNATURE ]'

fresh 0
upd stage
check "stage: a release is downloaded, verified and named KERN.new" '[ "$(state "$T/card")" = STAGED ] && [ -f "$T/card/KERN.new/install/RELEASE" ] && [ -f "$T/card/KERN.new/bin/kern-ui" ] && [ ! -e "$T/card/KERN.new.up" ]'
check "stage: the running build is untouched" '[ "$(cat "$T/card/KERN/bin/kern-ui")" != "NEW BUILD 1" ] && [ ! -e "$T/card/KERN-DATA/update/apply" ]'
check "stage: the archive is removed from the card afterwards" '[ -z "$(ls "$T/card/KERN-DATA/update/dl" 2>/dev/null | grep tar)" ]'
check "stage: the log tells what happened" 'grep -q "staged release 0.1.0" "$T/card/KERN-DATA/logs/update.log"'
upd stage
check "stage: running it again with the same release staged is not a second copy" '[ "$(state "$T/card")" = STAGED ]'

# The swap, as kern-launch does it.
upd apply
check "apply: asks for a swap at the next start, changes no folder yet" '[ -f "$T/card/KERN-DATA/update/apply" ] && [ -d "$T/card/KERN.new" ] && [ "$(cat "$T/card/KERN/bin/kern-ui")" != "NEW BUILD 1" ]'
(cd "$T/card/KERN/bin" && $USH ./kern-update boot > /dev/null 2>&1); rc=$?
check "boot: the swap exits 10 (kern-launch starts again)" '[ $rc = 10 ]'
check "boot: KERN is the new build, the old one is KERN.old-<id>, KERN.new is gone" '[ "$(cat "$T/card/KERN/bin/kern-ui")" = "NEW BUILD 1" ] && [ -d "$T/card/KERN.old-abcd1234" ] && [ ! -e "$T/card/KERN.new" ]'
check "boot: the new build is on trial" '[ -f "$T/card/KERN-DATA/update/trial" ] && [ ! -f "$T/card/KERN-DATA/update/apply" ]'
cp -r "$T/card" "$T/card.trial"   # for the "never confirmed" run below
(cd "$T/card/KERN/bin" && $USH ./kern-update confirm > /dev/null 2>&1)
check "confirm: the trial ends and the state is APPLIED" '[ ! -f "$T/card/KERN-DATA/update/trial" ] && [ "$(state "$T/card")" = APPLIED ]'
(cd "$T/card/KERN/bin" && $USH ./kern-update boot > /dev/null 2>&1); rc=$?
check "boot: a confirmed build starts as it is" '[ $rc = 0 ] && [ "$(cat "$T/card/KERN/bin/kern-ui")" = "NEW BUILD 1" ]'

# A swapped build that never confirmed: the next start puts the old one back.
(cd "$T/card.trial/KERN/bin" && $USH ./kern-update boot > /dev/null 2>&1); rc=$?
check "boot: an unconfirmed build is swapped back at the next start (exit 10)" '[ $rc = 10 ] && [ "$(cat "$T/card.trial/KERN/bin/kern-ui")" != "NEW BUILD 1" ] && [ "$(state "$T/card.trial")" = ROLLED_BACK ] && [ -d "$T/card.trial/KERN.failed" ]'
check "boot: the old build's kern-update runs after the rollback" '(cd "$T/card.trial/KERN/bin" && $USH ./kern-update boot > /dev/null 2>&1); [ $? = 0 ]'

# The player asks for the previous build, then for the newer one again. A stray KERN.old-* that sorts last by name
# (the ids are hashes) must not be taken for it: the folder the swap recorded is.
mkdir "$T/card/KERN.old-zzzz9999" && echo stray > "$T/card/KERN.old-zzzz9999/note"
upd rollback
(cd "$T/card/KERN/bin" && $USH ./kern-update boot > /dev/null 2>&1); rc=$?
check "rollback: the previous build is back and the newer one is staged as KERN.new" '[ $rc = 10 ] && [ "$(cat "$T/card/KERN/bin/kern-ui")" != "NEW BUILD 1" ] && [ "$(cat "$T/card/KERN.new/bin/kern-ui")" = "NEW BUILD 1" ] && [ "$(state "$T/card")" = ROLLED_BACK ]'
check "rollback: the build that ran before comes back, not the last old folder by name" '[ -f "$T/card/KERN/bin/kern-launch" ] && [ -f "$T/card/KERN.old-zzzz9999/note" ]'
upd apply
(cd "$T/card/KERN/bin" && $USH ./kern-update boot > /dev/null 2>&1); rc=$?
check "apply after a rollback goes forward again" '[ $rc = 10 ] && [ "$(cat "$T/card/KERN/bin/kern-ui")" = "NEW BUILD 1" ]'

# Things that must not work.
fresh 0
upd rollback
check "rollback: no previous build is FAILED NO PREVIOUS" '[ "$(msg "$T/card")" = "NO PREVIOUS" ]'
fresh 0
upd apply
check "apply: nothing staged is refused" '[ "$(msg "$T/card")" = "NOTHING STAGED" ] && [ ! -f "$T/card/KERN-DATA/update/apply" ]'
fresh 0
echo 2 > "$T/card/KERN/install/STARTER_ABI"
upd check
check "a release for another starter ABI is refused (NEW STARTER)" '[ "$(msg "$T/card")" = "NEW STARTER" ]'
fresh 0
(cd "$T/card/KERN/bin" && KERN_FW=20250101000000 $USH ./kern-update check > /dev/null 2>&1)
check "no min_fw in the manifest: any firmware" '[ "$(state "$T/card")" = AVAILABLE ]'
check "discard removes KERN.new and the request" 'upd stage; upd apply; upd discard; [ ! -e "$T/card/KERN.new" ] && [ ! -f "$T/card/KERN-DATA/update/apply" ] && [ "$(state "$T/card")" = NONE ]'

# min_fw
fresh 0
check "release.sh --min-fw" 'release "$T/build1" 2 0.2.0 "$T/out" --min-fw 20270101000000'
upd check
check "a firmware older than min_fw is OLD FIRMWARE (release 2 is the latest now)" '[ "$(msg "$T/card")" = "OLD FIRMWARE" ]'
(cd "$T/card/KERN/bin" && KERN_FW=20270601000000 $USH ./kern-update check > /dev/null 2>&1)
check "a newer firmware is fine" '[ "$(state "$T/card")" = AVAILABLE ]'

# A tampered archive: same manifest, different bytes. And a hostile archive, honestly signed.
fresh 0
cp "$T/out/stable/kern-2.tar" "$T/out/stable/kern-2.tar.good"
head -c 100000 "$T/out/stable/kern-2.tar.good" > "$T/out/stable/kern-2.tar"
(cd "$T/card/KERN/bin" && KERN_FW=20270601000000 $USH ./kern-update stage > "$T/upd.out" 2>&1)
check "stage: a truncated or tampered archive is CORRUPT and leaves nothing" '[ "$(msg "$T/card")" = CORRUPT ] && [ ! -e "$T/card/KERN.new" ] && [ ! -e "$T/card/KERN.new.up" ]'
mv "$T/out/stable/kern-2.tar.good" "$T/out/stable/kern-2.tar"

# A path outside the folder, and a symlink: built by hand and signed with the real key.
for kind in traversal symlink; do
	SEQE=9
	rm -rf "$T/ev"; mkdir -p "$T/ev/tree"
	cp -a "$T/build1/KERN/." "$T/ev/tree/"
	printf 'seq=%s\nversion=9.9.9\n' "$SEQE" > "$T/ev/tree/install/RELEASE"
	case $kind in
	traversal) mkdir -p "$T/ev/up"; echo bad > "$T/ev/up/evil"; tar --owner=0 --group=0 -cf "$T/ev/a.tar" -C "$T/ev/tree" . --transform 's,^\./bin/kern-ui,../evil,' ;;
	symlink) ln -s /etc/passwd "$T/ev/tree/share/x"; tar --owner=0 --group=0 -cf "$T/ev/a.tar" -C "$T/ev/tree" . ;;
	esac
	set -- $("$FETCH" sha512 "$T/ev/a.tar")
	mkdir -p "$T/ev/rel"; cp "$T/ev/a.tar" "$T/ev/rel/kern-$SEQE.tar"
	printf '{"format":1,"product":"kern","seq":%s,"version":"9.9.9","archive":"kern-%s.tar","size":%s,"sha512":"%s","starter_abi":1,"min_fw":"","notes":"x"}\n' "$SEQE" "$SEQE" "$2" "$1" > "$T/ev/rel/manifest.json"
	"$SIGN" sign "$T/a.key" "$T/ev/rel/manifest.json" "$T/ev/rel/manifest.json.sig"
	fresh 0
	upd stage-local "$T/ev/rel"
	check "a signed archive with a $kind entry is refused and nothing is staged" '[ "$(state "$T/card")" = FAILED ] && [ ! -e "$T/card/KERN.new" ] && [ ! -e "$T/card/KERN.new.up" ] && [ ! -e "$T/evil" ]'
done

# ---------------------------------------------------------------- channels: DEV for every build, STABLE for what was promoted

updc() {   # CHANNEL command...   (a firmware new enough for every release here)
	ch=$1; shift
	(cd "$T/card/KERN/bin" && KERN_FW=20270601000000 KERN_UPD_CHANNEL=$ch $USH ./kern-update "$@" > "$T/upd.out" 2>&1)
}
check "release.sh --channel dev --seq next numbers after the highest of every channel" 'release "$T/build1" next 0.3.0-dev1 "$T/out" --channel dev && [ "$("$FETCH" field "$T/out/dev/manifest.json" seq)" = 3 ] && [ "$("$FETCH" field "$T/out/dev/manifest.json" channel)" = dev ]'
check "a dev release is not in the stable folder" '[ ! -e "$T/out/stable/kern-3.tar" ] && [ "$("$FETCH" field "$T/out/stable/manifest.json" seq)" = 2 ]'
fresh 0
updc stable check
check "a STABLE card is offered the newest promoted release (2), not the dev build" '[ "$(state "$T/card")" = AVAILABLE ] && [ "$(sed -n "s/^seq=//p" "$T/card/KERN-DATA/update/state")" = 2 ]'
fresh 0
updc dev check
check "a DEV card is offered the newest build (3)" '[ "$(state "$T/card")" = AVAILABLE ] && [ "$(sed -n "s/^seq=//p" "$T/card/KERN-DATA/update/state")" = 3 ]'
fresh 0
mkdir -p "$T/card/KERN-DATA/update"; echo dev > "$T/card/KERN-DATA/update/channel"
(cd "$T/card/KERN/bin" && KERN_FW=20270601000000 $USH ./kern-update check > "$T/upd.out" 2>&1)
check "KERN-DATA/update/channel picks the channel when the engine passes none" '[ "$(sed -n "s/^seq=//p" "$T/card/KERN-DATA/update/state")" = 3 ]'
fresh 0
updc '../etc' check
check "a channel name with a path in it falls back to stable" '[ "$(sed -n "s/^seq=//p" "$T/card/KERN-DATA/update/state")" = 2 ]'
# a manifest of another channel under this channel's name
mkdir -p "$T/out/odd"; cp "$T/out/dev/manifest.json" "$T/out/dev/manifest.json.sig" "$T/out/dev/kern-3.tar" "$T/out/odd/"
fresh 0
updc odd check
check "a manifest that names another channel than the folder it came from is WRONG CHANNEL" '[ "$(msg "$T/card")" = "WRONG CHANNEL" ]'
rm -rf "$T/out/odd"
# promote
check "promote refuses a release that was never published to the source channel" '! sh "$UPD/release.sh" --promote 99 --from dev --channel stable --key "$T/a.key" --out "$T/out" 2>/dev/null'
check "promote: DEV 3 to STABLE with the same archive and a new signed manifest" 'sh "$UPD/release.sh" --promote 3 --from dev --channel stable --key "$T/a.key" --out "$T/out" > "$T/promote.log" 2>&1 && [ "$("$FETCH" field "$T/out/stable/manifest.json" seq)" = 3 ] && [ "$("$FETCH" field "$T/out/stable/manifest.json" channel)" = stable ] && [ "$("$FETCH" field "$T/out/stable/manifest.json" promoted_from)" = dev ] && cmp -s "$T/out/dev/kern-3.tar" "$T/out/stable/kern-3.tar" && [ "$("$FETCH" field "$T/out/stable/manifest.json" sha512)" = "$("$FETCH" field "$T/out/dev/manifest.json" sha512)" ]'
check "promote: the notes of the dev build carry over" '[ "$("$FETCH" field "$T/out/stable/manifest.json" notes)" = "release 0.3.0-dev1" ]'
check "promote: the same release again is refused (a channel only moves forward)" '! sh "$UPD/release.sh" --promote 3 --from dev --channel stable --key "$T/a.key" --out "$T/out" 2>/dev/null'
fresh 0
updc stable stage
check "a STABLE card now stages the promoted release (3), and the archive is the one that was tested" '[ "$(state "$T/card")" = STAGED ] && [ "$(sed -n "s/^seq=//p" "$T/card/KERN.new/install/RELEASE")" = 3 ] && [ "$(sed -n "s/^version=//p" "$T/card/KERN.new/install/RELEASE")" = 0.3.0-dev1 ]'
fresh 3
updc dev check
check "a card on the newest release is up to date on either channel" '[ "$(state "$T/card")" = UP_TO_DATE ]'

# The offline route: a stick (or KERN-DATA/Update) with the three files.
fresh 0
mkdir -p "$T/card/KERN-DATA/Samples/USB/STICK/KERN-UPDATE"
cp "$T/out/stable/manifest.json" "$T/out/stable/manifest.json.sig" "$T/out/stable/kern-3.tar" "$T/card/KERN-DATA/Samples/USB/STICK/KERN-UPDATE/"
(cd "$T/card/KERN/bin" && KERN_FW=20270601000000 $USH ./kern-update scan > "$T/upd.out" 2>&1)
check "scan: a release on a USB stick is staged without a network" '[ "$(state "$T/card")" = STAGED ] && [ -d "$T/card/KERN.new" ]'
fresh 0
(cd "$T/card/KERN/bin" && $USH ./kern-update scan > "$T/upd.out" 2>&1)
check "scan: nothing to find is NO RELEASE" '[ "$(msg "$T/card")" = "NO RELEASE" ]'
fresh 0
mkdir -p "$T/card/KERN-DATA/Update"
cp "$T/out/stable/manifest.json" "$T/out/stable/manifest.json.sig" "$T/out/stable/kern-3.tar" "$T/card/KERN-DATA/Update/"
echo tamper >> "$T/card/KERN-DATA/Update/kern-3.tar"
(cd "$T/card/KERN/bin" && KERN_FW=20270601000000 $USH ./kern-update scan > "$T/upd.out" 2>&1)
check "scan: a tampered archive on the card is CORRUPT" '[ "$(msg "$T/card")" = CORRUPT ] && [ ! -e "$T/card/KERN.new" ]'

# Two at once: the second one waits.
fresh 0
mkdir -p "$T/card/KERN-DATA/update/lock"; echo $$ > "$T/card/KERN-DATA/update/lock/pid"
upd check; rc=$?
check "a second run while one is going is told to wait" 'grep -q busy "$T/upd.out"'

# ---------------------------------------------------------------- the reference web service

python3 "$UPD/server/kern-update-server.py" "$T/out" --port 18083 2>/dev/null & PIDS="$PIDS $!"
sleep 1
check "server: manifest.json under a channel" '"$FETCH" get http://localhost:18083/stable/manifest.json "$T/s1" && cmp -s "$T/s1" "$T/out/stable/manifest.json"'
check "server: an archive" '"$FETCH" get http://localhost:18083/stable/kern-3.tar "$T/s2" --sha512 "$("$FETCH" field "$T/out/stable/manifest.json" sha512)" --size "$("$FETCH" field "$T/out/stable/manifest.json" size)" && [ -f "$T/s2" ]'
check "server: no directory listing" '! "$FETCH" get http://localhost:18083/stable/ "$T/s3" 2>/dev/null'
check "server: no path that climbs out" '! "$FETCH" get http://localhost:18083/stable/../../../etc/passwd "$T/s4" 2>/dev/null && [ ! -e "$T/s4" ]'
check "server: no other file names" '! "$FETCH" get http://localhost:18083/stable/plain.json "$T/s5" 2>/dev/null'
fresh 0
echo "http://localhost:18083" > "$T/card/KERN/install/update-url"
(cd "$T/card/KERN/bin" && KERN_FW=20270601000000 $USH ./kern-update check > "$T/upd.out" 2>&1)
check "server: kern-update check against the reference service" '[ "$(state "$T/card")" = AVAILABLE ]'
# On an exFAT card (case-insensitive) KERN-DATA/Update, where a release for FROM STICK waits, is the same folder as the
# updater's own KERN-DATA/update: its cache must not use the names manifest.json / manifest.json.sig.
check "server: check keeps its cache out of manifest.json (a FROM STICK release in the same folder survives)" '[ ! -e "$T/card/KERN-DATA/update/manifest.json" ] && [ ! -e "$T/card/KERN-DATA/update/manifest.json.sig" ] && [ -f "$T/card/KERN-DATA/update/last.json" ]'

# ---------------------------------------------------------------- publish.sh: kern.einblick.dev's files

mkdir -p "$T/site/public"
pub() { KERN_SITE="$T/site" KERN_RELEASE_PUB="$1" KERN_FETCH="$FETCH" sh "$UPD/server/publish.sh" "$T/out" > "$T/pub.out" 2>&1; }
check "publish: assembles every channel and the public key" 'pub "$T/a.pub" && [ -f "$T/site/public/stable/kern-3.tar" ] && [ -f "$T/site/public/dev/manifest.json.sig" ] && cmp -s "$T/a.pub" "$T/site/public/release.pub"'
check "publish: only the archive a manifest names goes up" '[ ! -e "$T/site/public/stable/kern-2.tar" ]'
check "publish: a manifest the key did not sign is refused" '! pub "$T/b.pub"'
check "publish: a missing key is refused" '! pub "$T/none.pub"'
cp "$T/out/stable/manifest.json" "$T/m.keep"; echo " " >> "$T/out/stable/manifest.json"
check "publish: a changed manifest is refused" '! pub "$T/a.pub"'
cp "$T/m.keep" "$T/out/stable/manifest.json"
check "site: build.py makes the home, releases and install pages" 'python3 -I "$UPD/site/build.py" --out "$T/pages" > /dev/null && [ -f "$T/pages/index.html" ] && [ -f "$T/pages/releases/index.html" ] && [ -f "$T/pages/install/index.html" ] && grep -q "manifest.json" "$UPD/site/public/_headers"'
check "site: the install page is INSTALL.md (headings, a table, the autorun step, the ssh lines, a link to the shell guide)" 'grep -q "id=\"3-run-the-installer-from-the-card\"" "$T/pages/install/index.html" && grep -q "KERN-INSTALL-LOG.txt" "$T/pages/install/index.html" && grep -q "id=\"install-over-ssh-instead\"" "$T/pages/install/index.html" && grep -q "<table>" "$T/pages/install/index.html" && grep -q "sh /media/KERN/kern-starter/install.sh" "$T/pages/install/index.html" && grep -q "href=\"/install/shell/\"" "$T/pages/install/index.html"'
check "site: the shell install page is INSTALL-SHELL.md (the tar line, /tmp paths, a link back)" 'grep -q "id=\"3-send-the-installer-to-the-force\"" "$T/pages/install/shell/index.html" && grep -q "tar -cf - -C kern-starter" "$T/pages/install/shell/index.html" && grep -q "sh /tmp/kern-starter/install.sh" "$T/pages/install/shell/index.html" && grep -q "href=\"/install/\"" "$T/pages/install/shell/index.html"'
check "site: the install pages do not send a card-less install to /media or the card route to /tmp" '! grep -q "/media/KERN" "$T/pages/install/shell/index.html" && ! grep -q "sh /tmp/kern-starter" "$T/pages/install/index.html"'
check "site: no Markdown emphasis or links are left over on the install pages" '! grep -q "\*\*" "$T/pages/install/index.html" && ! grep -q "\](http" "$T/pages/install/index.html" && ! grep -q "\*\*" "$T/pages/install/shell/index.html" && ! grep -q "\](" "$T/pages/install/shell/index.html"'
check "site: the home and releases pages carry the no-warranty notice" 'grep -q "No warranty, use at your own risk" "$T/pages/index.html" && grep -q "No warranty, use at your own risk" "$T/pages/releases/index.html"'
printf '# T\n\n<div>raw</div>\n' > "$T/bad.md"
check "site: build.py refuses raw HTML in the Markdown instead of printing it wrongly" '! python3 -I "$UPD/site/build.py" --out "$T/pages2" --install "$T/bad.md" 2> /dev/null'
check "publish: a 404.html exists, so a missing file is a real 404 and not the page" '[ -f "$UPD/site/public/404.html" ]'
check "publish: deploys the production branch" 'grep -q -- "--branch main" "$UPD/server/publish.sh"'

# ---------------------------------------------------------------- card-zip.sh: the first-install downloads

cz() { sh "$UPD/card-zip.sh" --out "$T/out" --channel "$1" --key "${2:-$T/a.key}" > "$T/cz.log" 2>&1; }
check "card-zip: makes the card zip, the starter zip and a signed card.json for DEV" 'cz dev && ls "$T"/out/dev/kern-card-0.3.0-dev1.zip "$T"/out/dev/kern-starter-abi1-r3.zip "$T"/out/dev/card.json "$T"/out/dev/card.json.sig > /dev/null'
check "card-zip: the card.json signature verifies and names the zips" '"$FETCH" verify "$T/a.pub" "$T/out/dev/card.json" "$T/out/dev/card.json.sig" && [ "$("$FETCH" field "$T/out/dev/card.json" card_zip)" = kern-card-0.3.0-dev1.zip ] && [ "$("$FETCH" field "$T/out/dev/card.json" card_sha512)" = "$(sha512sum "$T/out/dev/kern-card-0.3.0-dev1.zip" | cut -d" " -f1)" ]'
mkdir "$T/cz1" && python3 -I -c "import zipfile,sys; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])" "$T/out/dev/kern-card-0.3.0-dev1.zip" "$T/cz1"
check "card-zip: the card zip is KERN/ and KERN-DATA/ at its root, nothing else" '[ "$(ls "$T/cz1" | tr "\n" " ")" = "KERN KERN-DATA " ]'
check "card-zip: its KERN/ is the release archive's, with install/RELEASE" 'mkdir "$T/cz1t" && tar -xf "$T/out/dev/kern-3.tar" -C "$T/cz1t" && diff -r "$T/cz1t" "$T/cz1/KERN" > /dev/null && grep -q "^seq=3" "$T/cz1/KERN/install/RELEASE"'
check "card-zip: KERN-DATA holds the demo project" '[ -f "$T/cz1/KERN-DATA/Projects/NOCTURNE/project.kern" ]'
mkdir "$T/cz2" && python3 -I -c "import zipfile,sys; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])" "$T/out/dev/kern-starter-abi1-r3.zip" "$T/cz2"
check "card-zip: the starter zip has the installer, its stub and no card folder" '[ -f "$T/cz2/kern-starter/install.sh" ] && [ -f "$T/cz2/kern-starter/verify.sh" ] && [ -f "$T/cz2/kern-starter/stub/kern-boot.service" ] && [ -f "$T/cz2/kern-starter/data-kern/kern-boot.sh" ] && [ ! -e "$T/cz2/kern-starter/card" ]'
check "card-zip: the starter zip has autorun.sh at its top level, calling install.sh --autorun and logging to the card" '[ -f "$T/cz2/autorun.sh" ] && head -n 1 "$T/cz2/autorun.sh" | grep -q "^#!/bin/sh" && grep -q "install.sh\" --autorun" "$T/cz2/autorun.sh" && grep -q "KERN-INSTALL-LOG.txt" "$T/cz2/autorun.sh" && ! grep -q "$(printf "\r")" "$T/cz2/autorun.sh" && sh -n "$T/cz2/autorun.sh"'
check "card-zip: install.sh --autorun on a host refuses and writes nothing (no root, no Force)" 'cd /tmp && ! sh "$T/cz2/kern-starter/install.sh" --autorun < /dev/null > "$T/autorun-refuse.txt" 2>&1 && grep -q "REFUSED" "$T/autorun-refuse.txt" && ! grep -q "Type yes" "$T/autorun-refuse.txt"'
check "card-zip: the starter zip has the user-facing README and no spike notes" 'grep -q "^# KERN starter installer" "$T/cz2/kern-starter/README.md" && ! grep -qi "spike\|HANDOVER\|\[V:S" "$T/cz2/kern-starter/README.md" && [ ! -e "$T/cz2/kern-starter/ROLLBACK.md" ] && ! grep -rl "ROLLBACK.md" "$T/cz2/kern-starter" | grep -q .'
check "card-zip: no private key and no Akai file in either zip" '! grep -rIl "kern-release-v1\|BEGIN .*PRIVATE" "$T/cz1" "$T/cz2" | grep -q .; ! find "$T/cz1" "$T/cz2" -iname "*.akai" | grep -q .'
cp "$T/out/dev/kern-card-0.3.0-dev1.zip" "$T/zip.keep"; cz dev; 
check "card-zip: the same input gives the same zip bytes" 'cmp -s "$T/zip.keep" "$T/out/dev/kern-card-0.3.0-dev1.zip"'
check "card-zip: a promoted STABLE release gets the same card zip as its DEV original" 'cz stable && cmp -s "$T/out/stable/kern-card-0.3.0-dev1.zip" "$T/out/dev/kern-card-0.3.0-dev1.zip"'
check "card-zip: a missing key is refused" '! cz dev "$T/none.key"'
check "card-zip: a channel with no release is refused" '! cz nochannel'
cp "$T/out/dev/kern-3.tar" "$T/tar.keep"; echo x >> "$T/out/dev/kern-3.tar"
check "card-zip: an archive that does not match its manifest is refused" '! cz dev'
cp "$T/tar.keep" "$T/out/dev/kern-3.tar"
check "publish: the first-install zips and card.json go up with the channel" 'cz dev && pub "$T/a.pub" && ls "$T"/site/public/dev/kern-card-*.zip "$T"/site/public/dev/kern-starter-abi1-r3.zip "$T/site/public/dev/card.json" "$T/site/public/dev/card.json.sig" > /dev/null'
cp "$T/out/dev/card.json" "$T/cj.keep"; echo " " >> "$T/out/dev/card.json"
check "publish: a changed card.json is refused" '! pub "$T/a.pub"'
cp "$T/cj.keep" "$T/out/dev/card.json"
cp "$T/out/dev/kern-starter-abi1-r3.zip" "$T/sz.keep"; echo x >> "$T/out/dev/kern-starter-abi1-r3.zip"
check "publish: a zip that does not match card.json is refused" '! pub "$T/a.pub"'
cp "$T/sz.keep" "$T/out/dev/kern-starter-abi1-r3.zip"
check "publish: the headers cover the zips and card.json" 'grep -q "kern-card-\*.zip" "$UPD/site/public/_headers" && grep -q "card.json" "$UPD/site/public/_headers"'

# ---------------------------------------------------------------- kern-launch: the swap and the trial, end to end

# Fake builds whose engine and UI just sleep, started through the real kern-launch in force mode. The engine of the
# first build exits with status 11 (INSTALL) when asked: kern-launch must stop, start again, swap, and run build 2.
# It asks once (the flag file goes with it): build 2, started through the exec that swapped it in, must run on,
# and its own launcher must not inherit KERN_UPDATE_EXECED (a later INSTALL has to run kern-update boot again).
mklaunch_card() {   # DIR LABEL(what the engine stubs write)
	d=$1
	mkcard "$d" "${3:-0}" "$T/a.pub"
	cp "$KERN/launch/kern-launch.sh" "$d/KERN/bin/kern-launch"
	cat > "$d/KERN/bin/kern-engine" << EOS
#!/bin/sh
echo "engine $2" >> "$d/KERN-DATA/ran"
echo \$\$ > "\$KERN_READY_FILE"
[ "$2" = build-1 ] && [ -f "$d/KERN-DATA/exit11" ] && { rm -f "$d/KERN-DATA/exit11"; sleep 2; exit 11; }
sleep 60
EOS
	cat > "$d/KERN/bin/kern-ui" << 'EOS'
#!/bin/sh
while [ ! -s "$KERN_ENGINE_READY_FILE" ]; do sleep 0.05; done
echo "$$ $(cat "$KERN_ENGINE_READY_FILE")" > "$KERN_READY_FILE"
sleep 60
EOS
	chmod +x "$d/KERN/bin/kern-engine" "$d/KERN/bin/kern-ui" "$d/KERN/bin/kern-launch"
	echo "$2" > "$d/KERN/bin/label"
}
stop_launch() {   # DIR
	k=$(cat "$1/run/kern-launch.pid" 2>/dev/null)
	[ -z "$k" ] || { kill -TERM "$k" 2>/dev/null; wait_for '! kill -0 "$k" 2>/dev/null' || true; }
	pkill -f "$1/KERN/bin" 2>/dev/null; true
}
if command -v pkill > /dev/null; then
	L=$T/lcard
	rm -rf "$L"
	mklaunch_card "$L" build-1; mkdir -p "$L/run"
	# build 2: what the release would hold
	rm -rf "$T/b2"; mkdir -p "$T/b2"; cp -a "$L/KERN" "$T/b2/KERN"; mkdir -p "$T/b2/KERN-DATA"
	sed -i 's/build-1/build-2/g' "$T/b2/KERN/bin/kern-engine"; echo build-2 > "$T/b2/KERN/bin/label"
		echo "bbbb2222 gcc 2026-12-14T11:00Z" > "$T/b2/KERN/kern.id"
	printf 'seq=2\nversion=0.2.0\n' > "$T/b2/KERN/install/RELEASE"
	cp -a "$T/b2/KERN" "$L/KERN.new"
	mkdir -p "$L/KERN-DATA/update"; : > "$L/KERN-DATA/update/apply"; : > "$L/KERN-DATA/exit11"
	rm -f "$L/KERN-DATA/exit11"
	(cd "$L" && KERN_RUN_DIR="$L/run" KERN_UPDATE_CONFIRM_S=3 sh "$L/KERN/bin/kern-launch" force > "$L/launch.out" 2>&1 &)
	wait_for '[ "$(state "$L")" = APPLIED ]' || true
	check "launch: a requested swap happens at start and build 2 runs" '[ "$(cat "$L/KERN/bin/label")" = build-2 ] && grep -q "engine build-2" "$L/KERN-DATA/ran" && ! grep -q "engine build-1" "$L/KERN-DATA/ran" && [ -d "$L"/KERN.old-* ]'
	check "launch: the trial ends after the confirm time (state APPLIED)" '[ "$(state "$L")" = APPLIED ] && [ ! -f "$L/KERN-DATA/update/trial" ]'
	stop_launch "$L"
	# INSTALL from a running build 1: the engine exits 11, kern-launch restarts itself and swaps.
	rm -rf "$L"
	mklaunch_card "$L" build-1; mkdir -p "$L/run"
	cp -a "$T/b2/KERN" "$L/KERN.new"
	mkdir -p "$L/KERN-DATA/update"; : > "$L/KERN-DATA/exit11"
	(cd "$L" && KERN_RUN_DIR="$L/run" KERN_UPDATE_CONFIRM_S=3 sh "$L/KERN/bin/kern-launch" force > "$L/launch.out" 2>&1 &)
	wait_for 'grep -q "engine build-1" "$L/KERN-DATA/ran" 2>/dev/null' || true
	: > "$L/KERN-DATA/update/apply"   # what kern-update apply writes; the engine then exits 11
	wait_for 'grep -q "engine build-2" "$L/KERN-DATA/ran" 2>/dev/null' || true
	check "launch: engine exit 11 restarts kern-launch, which swaps" '[ "$(cat "$L/KERN/bin/label")" = build-2 ] && grep -q "engine build-2" "$L/KERN-DATA/ran"'
	stop_launch "$L"
	# A build 2 whose kern-launch cannot even start would be caught by validate_tree (sh -n); one that crashes
	# before confirming is swapped back at the next start.
	rm -rf "$L"
	mklaunch_card "$L" build-1; mkdir -p "$L/run"
	cp -a "$T/b2/KERN" "$L/KERN.new"; printf '#!/bin/sh\nexit 1\n' > "$L/KERN.new/bin/kern-engine"
	mkdir -p "$L/KERN-DATA/update"; : > "$L/KERN-DATA/update/apply"
	(cd "$L" && KERN_RUN_DIR="$L/run" KERN_UPDATE_CONFIRM_S=3 sh "$L/KERN/bin/kern-launch" force > "$L/launch.out" 2>&1 &)
	wait_for 'grep -q "giving up" "$L/KERN-DATA/logs/kern.log" 2>/dev/null && ! pgrep -f "$L/KERN/bin/kern-launch" > /dev/null' || true
	check "launch: a new build whose engine keeps failing ends the session (crash loop guard)" '! pgrep -f "$L/KERN/bin/kern-launch" > /dev/null'
	(cd "$L" && KERN_RUN_DIR="$L/run" KERN_UPDATE_CONFIRM_S=3 sh "$L/KERN/bin/kern-launch" force > "$L/launch2.out" 2>&1 &)
	wait_for '[ "$(state "$L")" = ROLLED_BACK ]' || true
	check "launch: the next start goes back to the old build" '[ "$(cat "$L/KERN/bin/label")" = build-1 ] && [ "$(state "$L")" = ROLLED_BACK ]'
	stop_launch "$L"
else
	echo "  (kern-launch swap tests skipped: no pkill)"
fi

echo "update tests: $PASS passed, $FAILS failed"
[ $FAILS = 0 ]
