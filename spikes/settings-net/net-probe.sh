#!/bin/sh
# net-probe.sh: read-only. How the Force's network comes up and where its settings live, for KERN's
# SETTINGS > NETWORK page (docs/concept/23-settings.md). Runs on the Force over SSH, MPC running or
# KERN running:   ssh root@<force> sh -s < spikes/settings-net/net-probe.sh > out.txt
# Writes nothing: no files (not even /tmp), nothing to /proc or /sys, no scan, no connect, no
# systemctl verb but show/cat/status. Wi-Fi keys are never printed: service files show key names
# only, and a short list of non-secret values. Output is redacted on the device (same rules as
# spikes/probe/force-probe.sh, plus the SSID hex inside connman's service ids).

section() { echo; echo "==== $* ===="; }
run() { echo; echo "\$ $*"; sh -c "$*" 2>&1; }

p_main() {
	section "When"
	run "cat /proc/uptime"
	run "date -u"
	run "systemctl is-active acvs.service kern.service 2>/dev/null"

	section "Tools"
	for t in connmand wpa_cli wpa_supplicant iw ip rfkill dbus-send busctl bluetoothctl hciconfig timedatectl; do
		printf '%-14s %s\n' "$t" "$(command -v $t 2>/dev/null || echo -)"
	done
	run "connmand --version"
	run "wpa_supplicant -v | head -n 1"

	section "Interfaces"
	for n in /sys/class/net/*; do
		i=${n##*/}
		printf '%-8s oper=%s type=%s wireless=%s\n' "$i" "$(cat $n/operstate 2>/dev/null)" "$(cat $n/type 2>/dev/null)" \
			"$([ -d $n/wireless ] || [ -d $n/phy80211 ] && echo yes || echo no)"
	done
	run "ip -4 addr"
	run "ip route"

	section "connman: state over D-Bus (read-only Manager queries: no scan, no connect)"
	# MPC OS 3.10.1 has no connmanctl; busctl (systemd 255) speaks JSON. Names are withheld below.
	for m in GetProperties GetTechnologies GetServices; do
		echo; echo "\$ busctl --system --json=short call net.connman / net.connman.Manager $m"
		busctl --system --json=short call net.connman / net.connman.Manager $m 2>&1 |
			sed -r -e 's/("Name":\{"type":"s","data":")[^"]*"/\1<ssid>"/g' -e 's/("Address":\{"type":"s","data":")[^"]*"/\1<addr>"/g' \
				-e 's/("Gateway":\{"type":"s","data":")[^"]*"/\1<ip>"/g' -e 's/"(Nameservers|Timeservers)":\{"type":"as","data":\[[^]]*\]/"\1":<withheld>/g'
	done
	run "cat /proc/net/wireless"

	section "connman: configuration and stored state"
	run "systemctl cat connman.service"
	run "systemctl cat wpa_supplicant.service"
	run "cat /etc/connman/main.conf"
	run "ls -la /etc/connman /var/lib/connman"
	run "cat /var/lib/connman/settings"
	for d in /var/lib/connman/*/; do
		[ -f "$d/settings" ] || continue
		echo; echo "--- $(basename $d | sed -r 's/_[0-9a-fA-F]+_managed/_<ssidhex>_managed/')/settings (keys; values only for non-secret keys)"
		ls -la --full-time "$d" 2>/dev/null || ls -la "$d"
		sed -n -r -e '/^(Favorite|AutoConnect|Modified|IPv4\.method|IPv6\.method|IPv6\.privacy|Hidden|Frequency|Security)=/{p;d}' \
			-e 's/^([A-Za-z0-9_.]+)=.*$/\1=<withheld>/p' -e 's/^\[.*\]$/[<service>]/p' "$d/settings"
	done
	run "ls -la /var/lib/connman/*.config 2>/dev/null"
	run "grep -E ' /var | /data | /etc ' /proc/mounts"
	run "df -k /data"

	section "connman: journal this boot"
	run "journalctl -b -u connman --no-pager | tail -n 40"
	run "journalctl -b -u wpa_supplicant --no-pager | tail -n 15"

	section "Who uses connman"
	run "dbus-send --system --print-reply --dest=org.freedesktop.DBus / org.freedesktop.DBus.ListNames"
	run "grep -c net.connman /usr/bin/MPC"
	run "ls /etc/dbus-1/system.d/ /usr/share/dbus-1/system.d/ 2>/dev/null"

	section "Radio switches"
	for r in /sys/class/rfkill/rfkill*; do
		[ -d "$r" ] || continue
		printf '%s name=%s type=%s soft=%s hard=%s\n' "${r##*/}" "$(cat $r/name)" "$(cat $r/type)" "$(cat $r/soft)" "$(cat $r/hard)"
	done

	section "Other settings KERN may show"
	for b in /sys/class/backlight/*; do
		[ -d "$b" ] || continue
		printf '%s brightness=%s max=%s actual=%s perm=%s\n' "${b##*/}" "$(cat $b/brightness)" "$(cat $b/max_brightness)" \
			"$(cat $b/actual_brightness 2>/dev/null)" "$(ls -l $b/brightness | cut -c1-10)"
	done
	run "timedatectl 2>/dev/null || cat /etc/timezone"
	run "systemctl status systemd-timesyncd --no-pager | head -n 6"
	run "systemctl cat az01-network-midi.service"
	run "netstat -tuln"

	section "End"
	run "cat /proc/uptime"
}

redact() {
	h=$(uname -n 2>/dev/null | sed 's/[.]/\\./g')
	[ -n "$h" ] || h='<no-host>'
	echo "redact: on (ip, mac, uuid, ssid, ssid hex, password, host)"
	sed -r \
		-e 's/(^|[^0-9.])(10(\.[0-9]{1,3}){3}|192\.168(\.[0-9]{1,3}){2}|172\.(1[6-9]|2[0-9]|3[01])(\.[0-9]{1,3}){2}|169\.254(\.[0-9]{1,3}){2})/\1<ip>/g' \
		-e 's/([0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}/<mac>/g' \
		-e 's/(wifi|ethernet)_[0-9a-fA-F]{12}_/\1_<mac>_/g' \
		-e 's/(^|[^0-9a-fA-F:])(2[0-9a-fA-F]{3}|f[cd][0-9a-fA-F]{2}):[0-9a-fA-F:]+/\1<ipv6>/g' \
		-e 's/_[0-9a-fA-F]{2,64}_(managed|adhoc)/_<ssidhex>_\1/g' \
		-e 's/[0-9a-fA-F]{8}(-[0-9a-fA-F]{4}){3}-[0-9a-fA-F]{12}/<uuid>/g' \
		-e 's/([Pp]ass(word|phrase|wd)[[:space:]]*[:=][[:space:]]*)[^ ,;"]+/\1<redacted>/g' \
		-e "s/(^|[^A-Za-z])([Ss][Ss][Ii][Dd][=: ]+)('[^']*'|\"[^\"]*\"|[^ ]+)/\\1\\2<ssid>/g" \
		-e "s/(^|[^A-Za-z])((Name|SSID)[=: ]+)('[^']*'|\"[^\"]*\"|[^ ,]+)/\\1\\2<ssid>/g" \
		-e "s/$h/<host>/g"
}

p_main | redact
