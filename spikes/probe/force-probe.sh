#!/bin/sh
# SPIKE (M0) - throwaway, answers questions; nothing in kern/ uses it.
#
# Read-only probe of an Akai Force for KERN's concept phase. It replaces assumptions in
# docs/concept/ASSUMPTIONS.md with facts. Spec: docs/concept/01-target-platform.md, section 9.
#
# Run from the PC (output goes to stdout only):
#   ssh root@<force> sh -s < force-probe.sh > probe.txt
#   ssh root@<force> sh -s -- --pads < force-probe.sh > probe.txt    (adds the 30 s pad dump)
# or spikes/probe/run-probe.ps1 on Windows.
#
# Rules: writes no files (not even in /tmp); writes nothing to /proc or /sys; systemctl only with
# show, cat, status and list-units; opens no PCM or rawmidi device; changes no scheduling, affinity or
# governor; mounts nothing; runs no blkid (it can write a cache). Reads may update access times on
# file systems mounted without noatime; that is the kernel's metadata, no file content changes.
# Every block prints its command first; a missing tool prints n/a and the probe continues.

PROBE_VERSION=3
PADS=0
for a in "$@"; do
	case "$a" in
		--pads) PADS=1 ;;
	esac
done

export SYSTEMD_PAGER=cat SYSTEMD_COLORS=0 LC_ALL=C

have() { command -v "$1" >/dev/null 2>&1; }

# Progress goes to stderr (the PC terminal); results go to stdout (the probe file).
section() {
	printf '\n\n==== %s ====\n' "$*"
	echo "probe: $*" >&2
}

# run "<command line>": prints the line, then its output and errors. The lines are fixed strings
# in this file, never input from outside, so eval is safe here.
run() {
	printf '\n$ %s\n' "$1"
	c=${1%% *}
	if ! have "$c"; then
		echo "n/a ($c not found)"
		return 0
	fi
	eval "$1" 2>&1
	return 0
}

# val FILE...: one line per readable file, "path: value" (newlines and NULs become spaces).
val() {
	for f in "$@"; do
		[ -r "$f" ] || continue
		[ -f "$f" ] || continue
		printf '%s: %s\n' "$f" "$(tr '\0\n' '  ' < "$f" 2>/dev/null)"
	done
}

# dump FILE...: whole files, each under a header.
dump() {
	for f in "$@"; do
		if [ -r "$f" ] && [ -f "$f" ]; then
			printf '\n--- %s\n' "$f"
			cat "$f" 2>&1
		else
			printf '\n--- %s: n/a\n' "$f"
		fi
	done
}

# BusyBox before 1.30 wants "timeout -t SECS".
tmo() {
	s=$1
	shift
	if timeout 1 true >/dev/null 2>&1; then
		timeout "$s" "$@"
	else
		timeout -t "$s" "$@"
	fi
}

mpc_pid() {
	pidof MPC 2>/dev/null | cut -d' ' -f1
}

# Mount points of removable drives under /media (the card, sticks, SSDs), one per line.
media_mounts() {
	awk '$2 ~ /^\/media\// && $2 !~ /az01-internal/ { print $2 }' /proc/mounts
}

# ---------------------------------------------------------------------------------------------

p_header() {
	section "Probe"
	echo "probe version: $PROBE_VERSION"
	echo "pads section: $PADS"
	run "date"
	run "cat /proc/uptime"
	p=$(mpc_pid)
	echo "MPC running: ${p:-no}"
}

p_identity() {
	section "Identity (compatibility matrix)"
	run "uname -a"
	dump /etc/os-release
	val /sys/firmware/devicetree/base/model /sys/firmware/devicetree/base/compatible
	for f in /sys/firmware/devicetree/base/inmusic,*; do
		case "$f" in
			*serial*) continue ;;
		esac
		val "$f"
	done
	for f in /etc/*version* /etc/*release* /etc/az01/*version*; do
		[ -e "$f" ] || continue
		case "$f" in
			/etc/os-release) ;;
			*) dump "$f" ;;
		esac
	done
	run "ls -l /usr/bin/MPC /usr/bin/az01-launch-MPC"
}

p_cpu() {
	section "CPU (A41, A42, A20)"
	dump /proc/cpuinfo
	val /sys/devices/system/cpu/online /sys/devices/system/cpu/possible /sys/devices/system/cpu/present
	for c in /sys/devices/system/cpu/cpu[0-9]*; do
		[ -d "$c" ] || continue
		val "$c/cpufreq/scaling_governor" "$c/cpufreq/scaling_available_governors" \
			"$c/cpufreq/scaling_available_frequencies" "$c/cpufreq/cpuinfo_min_freq" \
			"$c/cpufreq/cpuinfo_max_freq" "$c/cpufreq/scaling_cur_freq"
		dump "$c/cpufreq/stats/time_in_state"
		for s in "$c"/cpuidle/state*; do
			[ -d "$s" ] && val "$s/name" "$s/latency"
		done
	done
	for i in /sys/devices/system/cpu/cpu0/cache/index*; do
		[ -d "$i" ] && val "$i/level" "$i/size" "$i/type"
	done
}

p_thermal() {
	section "Thermal (A20)"
	for z in /sys/class/thermal/thermal_zone*; do
		[ -d "$z" ] || continue
		val "$z/type" "$z/temp" "$z/policy" "$z"/trip_point_*_temp "$z"/trip_point_*_type
	done
	for d in /sys/class/thermal/cooling_device*; do
		[ -d "$d" ] && val "$d/type" "$d/cur_state" "$d/max_state"
	done
}

p_kernel() {
	section "Kernel config (A19, A30)"
	if [ -r /proc/config.gz ]; then
		run "zcat /proc/config.gz | grep -E 'PREEMPT|CONFIG_HZ|NO_HZ|RT_GROUP_SCHED|CGROUP|CPUSETS|CPU_ISOLATION|HOTPLUG_CPU|CPU_FREQ_GOV_|CONFIG_SND_|CONFIG_DRM_|EXFAT|FUSE|HIGH_RES_TIMERS|DM_VERITY|OVERLAY_FS|CONFIG_SECURITY|LOADPIN|CONFIG_IMA|CONFIG_EVM|MODULE_SIG|CONFIG_LSM'"
	else
		echo "/proc/config.gz: n/a"
	fi
	dump /proc/cmdline
}

p_rt() {
	section "RT scheduling (A19)"
	val /proc/sys/kernel/sched_rt_runtime_us /proc/sys/kernel/sched_rt_period_us \
		/proc/sys/kernel/sched_rr_timeslice_ms /sys/kernel/realtime
	run "grep cgroup /proc/mounts"
	val /sys/fs/cgroup/cgroup.controllers /sys/fs/cgroup/cgroup.subtree_control \
		/sys/fs/cgroup/cpuset.cpus.effective
	run "find /sys/fs/cgroup -maxdepth 3 \( -name cpu.rt_runtime_us -o -name cpuset.cpus -o -name cpuset.cpus.effective \) 2>/dev/null | head -n 40 | while read -r f; do printf '%s: %s\n' \"\$f\" \"\$(cat \"\$f\" 2>/dev/null)\"; done"
}

p_threads() {
	section "Threads and IRQs (A30, MPC's own RT settings)"
	dump /proc/interrupts
	echo
	echo "IRQ affinity (irq: cpus):"
	for i in /proc/irq/[0-9]*; do
		[ -r "$i/smp_affinity_list" ] && printf '%s: %s\n' "${i##*/}" "$(cat "$i/smp_affinity_list" 2>/dev/null)"
	done
	echo
	echo "Tasks (pid tid policy rt_priority cpu comm):"
	for f in /proc/[0-9]*/task/[0-9]*/stat; do
		l=$(cat "$f" 2>/dev/null) || continue
		p=${f#/proc/}
		p=${p%%/*}
		echo "$p $l"
	done | awk '
	{
		pid = $1; line = substr($0, length($1) + 2)
		i = index(line, "("); j = 0
		for (k = length(line); k > 0; k--) if (substr(line, k, 1) == ")") { j = k; break }
		if (i == 0 || j == 0) next
		tid = substr(line, 1, i - 2); comm = substr(line, i + 1, j - i - 1)
		n = split(substr(line, j + 2), f, " ")
		# f[1] is stat field 3, so stat field N is f[N-2]: processor 39, rt_priority 40, policy 41
		cpu = f[37]; prio = f[38]; pol = f[39]
		pn = pol
		if (pol == 0) pn = "OTHER"; else if (pol == 1) pn = "FIFO"; else if (pol == 2) pn = "RR"
		else if (pol == 3) pn = "BATCH"; else if (pol == 5) pn = "IDLE"; else if (pol == 6) pn = "DEADLINE"
		printf "%6s %6s %-8s %3s cpu%-2s %s\n", pid, tid, pn, prio, cpu, comm
	}'
	p=$(mpc_pid)
	if [ -n "$p" ]; then
		echo
		echo "MPC (pid $p):"
		run "grep -E 'Threads|Cpus_allowed_list|VmLck|VmRSS|VmHWM' /proc/$p/status"
		dump "/proc/$p/limits"
	else
		echo "MPC not running: its threads and limits are not recorded"
	fi
}

p_services() {
	section "Services (A17, A19, A52)"
	run "systemctl --version"
	run "systemctl show acvs -p Restart,RestartUSec,User,ExecStart,CPUAffinity,CPUSchedulingPolicy,CPUSchedulingPriority,LimitRTPRIO,LimitMEMLOCK,Slice,FragmentPath,DropInPaths,ActiveState,ActiveEnterTimestampMonotonic,ExecMainStartTimestampMonotonic"
	run "systemctl cat acvs --no-pager"
	run "systemctl status acvs --no-pager -n 0"
	run "systemctl list-units --type=service --state=running --no-pager --no-legend"
	run "systemctl list-units --all --no-pager --no-legend | grep -i -E 'acvs|mpc|az0|az01|mockba|midiloop|vnc|ssh|edisks|kern'"
	run "systemd-analyze"
	run "systemd-analyze blame --no-pager | head -n 40"
}

p_starter() {
	section "Starter hook points (A50, A51, A52, A53, A55, A57, A58)"
	echo "-- root filesystem (A57): device and options of /, device-mapper devices (dm-verity)"
	run "grep -E '^[^ ]+ / ' /proc/mounts"
	run "ls -l /dev/root /dev/mapper"
	run "ls /sys/block"
	dump /proc/self/mountinfo

	echo
	echo "-- /etc timing (A50): when systemd loaded its units, and when /etc, /data, /var were mounted"
	run "systemctl show -p UserspaceTimestampMonotonic,GeneratorsStartTimestampMonotonic,GeneratorsFinishTimestampMonotonic,UnitsLoadStartTimestampMonotonic,UnitsLoadFinishTimestampMonotonic,UnitsLoadTimestampMonotonic,FinishTimestampMonotonic"
	for u in etc.mount data.mount var.mount; do
		run "systemctl show $u -p What,Where,Options,ActiveState,FragmentPath,ActiveEnterTimestampMonotonic"
	done

	echo
	echo "-- units and drop-ins in /etc's upper layer, and whether systemd loaded them (A50)"
	up=/data/system/etc/overlay
	run "ls -la $up"
	run "ls -laR $up/systemd"
	dump "$up/.updated"
	if [ -d "$up/systemd" ]; then
		units=$(find "$up/systemd" \( -name '*.service' -o -name '*.service.d' -o -name '*.timer' -o -name '*.path' \) 2>/dev/null |
			while read -r x; do b=${x##*/}; echo "${b%.d}"; done | sort -u)
		for u in $units; do
			run "systemctl show $u -p LoadState,ActiveState,UnitFileState,FragmentPath,DropInPaths,ActiveEnterTimestampMonotonic"
		done
	fi
	# Entries only: Akai's comments are not copied into the repository.
	run "grep -v -E '^(#|\$)' /etc/az01/overlayfs.conf"
	run "ls -la /etc/az01"

	echo
	echo "-- where sshd's boot-time enablement came from (A50): the /etc upper layer, a generator, the rootfs or Developer mode"
	run "systemctl show sshd.service -p WantedBy,NeedDaemonReload,UnitFilePreset,ExecMainStartTimestampMonotonic"
	run "ls -la /etc/systemd/system/multi-user.target.wants /usr/lib/systemd/system/multi-user.target.wants"
	run "ls -la /usr/lib/systemd/system-generators /etc/systemd/system-generators"
	run "ls -laR /run/systemd/generator /run/systemd/generator.early /run/systemd/generator.late"
	run "journalctl -b --no-pager -o short-monotonic | grep -i -E 'sshd|Reloading' | head -n 40"
	run "systemctl show multi-user.target -p Wants --value | tr ' ' '\\n' | grep -n -E 'sshd|acvs'"
	run "ls /usr/lib/systemd/system-preset"
	run "grep -r -h -i -E 'ssh' /usr/lib/systemd/system-preset /etc/systemd/system-preset"
	echo "systemd's own milestones (a daemon-reload or re-exec after etc.mount would show here):"
	run "journalctl -b --no-pager -o short-monotonic | grep 'systemd\\[1\\]' | grep -i -E 'Queued start job|Startup finished|Reload|Reexec' | head -n 20"

	echo
	echo "-- journal of this boot: the order of mounts, loading and acvs (A50)"
	run "journalctl -b --no-pager -o short-monotonic | head -n 40"
	run "journalctl -b --no-pager -o short-monotonic | grep -i -E 'etc\.mount|Mounted /etc|Mounting /etc|overlay|edisksd|Reloading|daemon-reload|Reached target|acvs|az01-launch|mockba' | head -n 150"

	echo
	echo "-- card detection and mounting (A53)"
	run "ls -l /dev/disk/by-label"
	for t in findfs blkid systemd-run mount umount udevadm; do
		printf '%s: %s\n' "$t" "$(command -v "$t" 2>/dev/null || echo n/a)"
	done
	dump /etc/edisksd/main.conf
	run "ls -la /etc/edisksd"
	run "awk '\$2 ~ /^\\/media\\// { print \$1, \$2, \$3, \$4 }' /proc/mounts"
	echo "when the kernel saw the card reader and its partitions (the starter waits for them):"
	run "journalctl -b -k --no-pager -o short-monotonic | grep -E 'usb-storage|Attached SCSI|sd[a-z]: sd[a-z][0-9]|\\[sd[a-z]\\]|mmcblk1' | head -n 30"

	echo
	echo "-- sshd (A55): files only, never key contents"
	run "ls -l /usr/sbin/sshd /etc/ssh"
	run "systemctl show sshd.service -p LoadState,UnitFileState,ActiveState,FragmentPath"
	run "systemctl show sshd.socket -p LoadState,UnitFileState,ActiveState"

	echo
	# Developer mode (A58): the owner reads it in Preferences > Enhancements, and its /etc overlay shows in
	# mountinfo above. The probe does not inspect Akai's binaries, settings or access tooling (CLAUDE.md).

	echo
	echo "-- security modules (exec restrictions on the card would break the starter)"
	val /sys/kernel/security/lsm
	run "ls /sys/kernel/security"
}

p_journald() {
	section "Journald (A18)"
	dump /etc/systemd/journald.conf
	for f in /etc/systemd/journald.conf.d/* /usr/lib/systemd/journald.conf.d/*; do
		[ -f "$f" ] && dump "$f"
	done
	run "ls -ld /var/log/journal /run/log/journal"
	run "journalctl --disk-usage"
}

p_alsa() {
	section "ALSA (A02, A03, A05, A29)"
	dump /proc/asound/version /proc/asound/cards /proc/asound/devices /proc/asound/pcm /proc/asound/timers
	for c in /proc/asound/card[0-9]*; do
		[ -d "$c" ] || continue
		val "$c/id" "$c/usbid"
		dump "$c"/stream* "$c"/midi*
		for p in "$c"/pcm*; do
			[ -d "$p" ] || continue
			dump "$p/info"
			for s in "$p"/sub*; do
				[ -d "$s" ] && dump "$s/hw_params" "$s/sw_params" "$s/status"
			done
		done
	done
	dump /proc/asound/seq/clients
	run "amidi -l"
	run "aplay -l"
	run "arecord -l"
}

p_usb() {
	section "USB (surface and ADA2 links)"
	for d in /sys/bus/usb/devices/*; do
		[ -d "$d" ] || continue
		printf '%s' "${d##*/}"
		for a in idVendor idProduct speed manufacturer product bInterfaceNumber bInterfaceClass bInterfaceSubClass; do
			[ -r "$d/$a" ] && printf ' %s=%s' "$a" "$(cat "$d/$a" 2>/dev/null)"
		done
		echo
	done
}

p_input() {
	section "Input (A31)"
	dump /proc/bus/input/devices
	run "ls -l /dev/input /dev/input/by-path /dev/input/by-id"
}

p_display() {
	section "DRM and display (A15, A16)"
	for c in /sys/class/drm/*; do
		[ -d "$c" ] || continue
		val "$c/status" "$c/enabled" "$c/dpms"
		[ -r "$c/modes" ] && printf '%s/modes: %s\n' "$c" "$(tr '\n' ' ' < "$c/modes")"
	done
	val /sys/class/graphics/fb0/virtual_size /sys/class/graphics/fb0/bits_per_pixel \
		/sys/class/graphics/fb0/stride /sys/class/graphics/fb0/rotate /sys/class/graphics/fb0/name
	for b in /sys/class/backlight/*; do
		[ -d "$b" ] && val "$b/brightness" "$b/max_brightness" "$b/bl_power"
	done
	echo "inmusic,panel-rotation is a big-endian u32 (BusyBox od knows -b, not -A or -t):"
	run "od -b /sys/firmware/devicetree/base/inmusic,panel-rotation"
	if grep -q ' /sys/kernel/debug ' /proc/mounts; then
		for s in /sys/kernel/debug/dri/*/state; do
			dump "$s"
		done
	else
		echo "debugfs not mounted: DRM state skipped (the probe mounts nothing)"
	fi
}

p_gpu() {
	section "GPU userspace (A14, ADR-0009)"
	run "ls -l /usr/lib/libEGL* /usr/lib/libGLESv2* /usr/lib/libgbm* /usr/lib/libdrm* /usr/lib/libmali* /usr/lib/libgallium* /usr/lib/dri"
	if have strings; then
		for f in /usr/lib/libGLESv2.so* /usr/lib/libEGL.so* /usr/lib/libgallium*.so /usr/lib/dri/*.so; do
			[ -f "$f" ] || continue
			v=$(strings "$f" 2>/dev/null | grep -o -E 'Mesa [0-9]+\.[0-9]+[.0-9a-z-]*' | head -n 1)
			[ -n "$v" ] && echo "$f: $v"
		done
	else
		echo "strings: n/a (Mesa version not read)"
	fi
	p=$(mpc_pid)
	if [ -n "$p" ]; then
		run "awk '{ print \$6 }' /proc/$p/maps | grep -E 'EGL|GLES|gbm|drm|mali|dri|gallium|asound|SDL|freetype' | sort -u"
	fi
}

p_libs() {
	section "Libraries (A26)"
	for f in /lib/libc.so.6 /usr/lib/libc.so.6; do
		[ -f "$f" ] || continue
		run "strings $f | grep -E '^GLIBC_2\.[0-9]+$' | sort -t. -k2,2n | tail -n 1"
	done
	for f in /usr/lib/libstdc++.so.6; do
		[ -e "$f" ] || continue
		run "strings $f | grep -E '^GLIBCXX_3\.4\.[0-9]+$' | sort -t. -k3,3n | tail -n 1"
	done
	run "ls -l /usr/lib/libstdc++.so.6* /usr/lib/libasound.so.2* /usr/lib/libSDL* /usr/lib/libfreetype*"
	echo
	echo "Tools present (A49 and the probe's own needs):"
	for t in sh busybox bash python3 curl rsync tar gdb gdbserver strace perf aplay arecord amidi aseqdump evtest strings zcat timeout md5sum sha256sum netstat ss; do
		printf '%s: %s\n' "$t" "$(command -v "$t" 2>/dev/null || echo n/a)"
	done
}

p_memory() {
	section "Memory (A32)"
	dump /proc/meminfo
	val /proc/sys/vm/overcommit_memory /proc/sys/vm/min_free_kbytes /proc/sys/vm/swappiness
	run "ulimit -a"
}

p_storage() {
	section "Storage (A33, A43)"
	dump /proc/mounts
	run "df -k"
	dump /proc/filesystems
	for b in /sys/block/*; do
		[ -d "$b" ] || continue
		printf '%s -> %s\n' "${b##*/}" "$(readlink -f "$b" 2>/dev/null)"
		val "$b/queue/scheduler" "$b/queue/read_ahead_kb" "$b/queue/rotational" "$b/removable" "$b/size"
	done
	media_mounts | while read -r m; do
		printf '\n$ ls -la %s\n' "$m"
		ls -la "$m" 2>&1
	done
}

p_cardspeed() {
	section "Card read speed (A24)"
	card=$(awk '$2 ~ /^\/media\// && $2 !~ /az01-internal/ && ($3 == "exfat" || $3 == "vfat") { print $2; exit }' /proc/mounts)
	if [ -z "$card" ]; then
		echo "no exFAT or FAT card under /media: skipped"
		return 0
	fi
	f=$(find "$card" -maxdepth 4 -type f -size +65536k 2>/dev/null | head -n 1)
	if [ -z "$f" ]; then
		echo "no file over 64 MiB on $card: skipped"
		return 0
	fi
	echo "card: $card"
	echo "file: name withheld, $(ls -ln "$f" 2>/dev/null | awk '{ print $5 }') bytes"
	echo "note: if the file was read since boot, the page cache inflates this number"
	t0=$(cut -d' ' -f1 /proc/uptime)
	printf '\n$ dd if=<file> of=/dev/null bs=1M count=256\n'
	dd if="$f" of=/dev/null bs=1M count=256 2>&1
	t1=$(cut -d' ' -f1 /proc/uptime)
	echo "elapsed (s, from /proc/uptime): $t0 -> $t1"
}

p_pads() {
	section "Pad and control dump (A08, A11), --pads"
	if ! have aseqdump || ! have timeout; then
		echo "aseqdump or timeout: n/a; the control map moves to M1"
		return 0
	fi
	dump /proc/asound/seq/clients
	{
		echo
		echo "probe: PADS - for 30 s, press in this order:"
		echo "  1. the 64 pads, row by row from the top left"
		echo "  2. every button, left to right, top to bottom"
		echo "  3. each Q-Link: touch, turn right, turn left"
		echo "  4. the jog wheel: turn right, turn left, push"
	} >&2
	run "tmo 30 aseqdump -p 16:0,16:1"
	echo "probe: pads done" >&2
}

# ---------------------------------------------------------------------------------------------

# redact: filter between the probe and its output file. The output may end up in the repository
# (docs/concept/probe/) and, if KERN is published, in public. Scrubbed, each with a placeholder so the
# line still reads:
#   <ip>      private IPv4 addresses (10/8, 172.16/12, 192.168/16, 169.254/16), e.g. from netstat
#   <mac>     MAC and Bluetooth addresses
#   <uuid>    file system and partition UUIDs
#   <volid>   FAT/exFAT volume ids (XXXX-XXXX), which edisksd uses as mount point when a drive has no label
#   <redacted> anything after "serial...:" or "serial...=" (kernel command line, /proc/cpuinfo, USB log
#             lines), input Uniq=, and password values (MPC.settings, config lines)
#   <serial>  the serial part of /dev/input/by-id names
#   <ssid>    Wi-Fi network names
#   <host>    the host name at the start of "uname -a" and of journal lines
#   systemd's escaped device names (\x2d for -) get the same uuid, volid and serial rules; MBR PARTUUIDs
#   become <uuid>; Akai's crash-report key (sentry_key=) becomes <redacted>
# Kept on purpose: volume labels (KERN, the MockbaMod card's label), device paths,
# product codes and public addresses. The card speed test
# withholds the file name itself. BusyBox sed takes -r for extended regular expressions.
redact() {
	h=$(uname -n 2>/dev/null | sed 's/[.]/\\./g')
	[ -n "$h" ] || h='<no-host>'
	echo "redact: on (ip, mac, uuid, volid, partuuid, serial, uniq, by-id serial, ssid, password, sentry key, host)"
	sed -r \
		-e 's/(^|[^0-9.])(10(\.[0-9]{1,3}){3}|192\.168(\.[0-9]{1,3}){2}|172\.(1[6-9]|2[0-9]|3[01])(\.[0-9]{1,3}){2}|169\.254(\.[0-9]{1,3}){2})/\1<ip>/g' \
		-e 's/([0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}/<mac>/g' \
		-e 's/[0-9a-fA-F]{8}(-[0-9a-fA-F]{4}){3}-[0-9a-fA-F]{12}/<uuid>/g' \
		-e 's/(^|[^0-9A-Za-z-])[0-9A-F]{4}-[0-9A-F]{4}([^0-9A-Za-z-]|$)/\1<volid>\2/g' \
		-e 's/([Ss]erial[-_A-Za-z]*[[:space:]]*[:=][[:space:]]*)[^ ,;]+/\1<redacted>/g' \
		-e 's/([Pp]assword"? val=")[^"]*"/\1<redacted>"/g' \
		-e 's/([Pp]ass(word|phrase|wd)[[:space:]]*[:=][[:space:]]*)[^ ,;"]+/\1<redacted>/g' \
		-e 's/[0-9a-fA-F]{8}(\\x2d[0-9a-fA-F]{4}){3}\\x2d[0-9a-fA-F]{12}/<uuid>/g' \
		-e 's/(uuid-)[0-9A-Fa-f]{4}\\x2d[0-9A-Fa-f]{4}/\1<volid>/g' \
		-e 's/([Pp][Aa][Rr][Tt][Uu][Uu][Ii][Dd][-=])[0-9a-fA-F]{8}(-|\\x2d)[0-9a-fA-F]{2}([^0-9a-fA-F]|$)/\1<uuid>\3/g' \
		-e 's/(sentry_key=)[0-9a-fA-F]+/\1<redacted>/g' \
		-e 's/^(U: Uniq=).+$/\1<redacted>/' \
		-e 's/(usb(-|\\x2d)[A-Za-z0-9_.]*_)[0-9A-Za-z]*[0-9][0-9A-Za-z]{5,}((-|\\x2d)[0-9]+:[0-9]+|(-if[0-9]+)?-(event|mouse|joystick|kbd))/\1<serial>\3/g' \
		-e "s/(^|[^A-Za-z])([Ss][Ss][Ii][Dd][=: ]+)('[^']*'|\"[^\"]*\"|[^ ]+)/\\1\\2<ssid>/g" \
		-e "s/^(Linux )$h( )/\\1<host>\\2/" \
		-e "s/^(\\[ *[0-9.]+\\] )$h( )/\\1<host>\\2/"
}

main() {
	p_header
	p_identity
	p_cpu
	p_thermal
	p_kernel
	p_rt
	p_threads
	p_services
	p_starter
	p_journald
	p_alsa
	p_usb
	p_input
	p_display
	p_gpu
	p_libs
	p_memory
	p_storage
	p_cardspeed
	[ "$PADS" = 1 ] && p_pads
	section "End"
	run "cat /proc/uptime"
}

main | redact
echo "probe: done" >&2
