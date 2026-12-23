#!/bin/sh
# Padavan K2P AI Guard Controller
# Manages: ml-qosd v2 (JA3 + Sliding Window), ping-guard (Kalman + CUSUM), wifi-ai-guard v2 (Spectral Overlap + Contextual TS)

MLQOSD_EN="$(nvram get aiguard_mlqosd_enable)"
PINGG_EN="$(nvram get aiguard_pingguard_enable)"
WIFIAI_EN="$(nvram get aiguard_wifiai_enable)"
SW_MODE="$(nvram get sw_mode)"

WAN_IF="$(nvram get wan0_ifname)"
[ -z "$WAN_IF" ] && WAN_IF="eth3"
LAN_IP="$(ip -4 addr show dev br0 2>/dev/null | awk '/inet /{print $2; exit}' | cut -d/ -f1)"
[ -z "$LAN_IP" ] && LAN_IP="$(nvram get lan_ipaddr_t)"
[ -z "$LAN_IP" ] && LAN_IP="$(nvram get lan_ipaddr)"
[ -z "$LAN_IP" ] && LAN_IP="192.168.0.1"
LAN_MASK="$(nvram get lan_netmask)"
[ -z "$LAN_MASK" ] && LAN_MASK="255.255.255.0"

MAX_DL="$(nvram get aiguard_max_dl)"
[ -z "$MAX_DL" ] && MAX_DL="600"
MAX_UL="$(nvram get aiguard_max_ul)"
[ -z "$MAX_UL" ] && MAX_UL="100"
PING_TARGET="$(nvram get aiguard_ping_target)"
PING_SPIKE="$(nvram get aiguard_ping_spike)"
[ -z "$PING_SPIKE" ] && PING_SPIKE="12"
WIFI_INTV="$(nvram get aiguard_wifi_interval)"
[ -z "$WIFI_INTV" ] && WIFI_INTV="1800"

stop_tc_rules() {
	tc qdisc del dev "$WAN_IF" root 2>/dev/null
	tc qdisc del dev "$WAN_IF" ingress 2>/dev/null
	tc qdisc del dev ifb0 root 2>/dev/null
	ip link set dev ifb0 down 2>/dev/null
}

stop_iptables_nfq() {
	iptables -t mangle -D FORWARD -j AIGUARD_MLQOS 2>/dev/null
	iptables -t mangle -F AIGUARD_MLQOS 2>/dev/null
	iptables -t mangle -X AIGUARD_MLQOS 2>/dev/null
}

setup_tc_hierarchy() {
	local ul_k=$((MAX_UL * 1000))
	local dl_k=$((MAX_DL * 1000))
	modprobe ifb 2>/dev/null
	ip link add name ifb0 type ifb 2>/dev/null
	ip link set dev ifb0 up 2>/dev/null

	# Egress HTB + fq_codel (no CAKE)
	tc qdisc del dev "$WAN_IF" root 2>/dev/null
	tc qdisc add dev "$WAN_IF" root handle 1: htb default 20 r2q 100
	tc class add dev "$WAN_IF" parent 1: classid 1:1 htb rate "${ul_k}kbit" ceil "${ul_k}kbit"
	tc class add dev "$WAN_IF" parent 1:1 classid 1:10 htb rate "$((ul_k * 30 / 100))kbit" ceil "${ul_k}kbit" prio 1
	tc class add dev "$WAN_IF" parent 1:1 classid 1:20 htb rate "$((ul_k * 35 / 100))kbit" ceil "${ul_k}kbit" prio 2
	tc class add dev "$WAN_IF" parent 1:1 classid 1:30 htb rate "$((ul_k * 20 / 100))kbit" ceil "${ul_k}kbit" prio 3
	tc class add dev "$WAN_IF" parent 1:1 classid 1:40 htb rate "$((ul_k * 15 / 100))kbit" ceil "${ul_k}kbit" prio 4
	for c in 10 20 30 40; do
		tc qdisc add dev "$WAN_IF" parent 1:$c handle ${c}: fq_codel quantum 300 noecn 2>/dev/null
		tc filter add dev "$WAN_IF" parent 1: protocol ip prio $c handle 0x$c fw flowid 1:$c 2>/dev/null
	done

	# Ingress -> ifb0 HTB + fq_codel
	tc qdisc del dev "$WAN_IF" ingress 2>/dev/null
	tc qdisc add dev "$WAN_IF" handle ffff: ingress
	tc filter add dev "$WAN_IF" parent ffff: protocol ip u32 match u32 0 0 action mirred egress redirect dev ifb0 2>/dev/null

	tc qdisc del dev ifb0 root 2>/dev/null
	tc qdisc add dev ifb0 root handle 1: htb default 20 r2q 100
	tc class add dev ifb0 parent 1: classid 1:1 htb rate "${dl_k}kbit" ceil "${dl_k}kbit"
	tc class add dev ifb0 parent 1:1 classid 1:10 htb rate "$((dl_k * 25 / 100))kbit" ceil "${dl_k}kbit" prio 1
	tc class add dev ifb0 parent 1:1 classid 1:20 htb rate "$((dl_k * 35 / 100))kbit" ceil "${dl_k}kbit" prio 2
	tc class add dev ifb0 parent 1:1 classid 1:30 htb rate "$((dl_k * 25 / 100))kbit" ceil "${dl_k}kbit" prio 3
	tc class add dev ifb0 parent 1:1 classid 1:40 htb rate "$((dl_k * 15 / 100))kbit" ceil "${dl_k}kbit" prio 4
	for c in 10 20 30 40; do
		tc qdisc add dev ifb0 parent 1:$c handle ${c}: fq_codel quantum 300 noecn 2>/dev/null
		tc filter add dev ifb0 parent 1: protocol ip prio $c handle 0x$c fw flowid 1:$c 2>/dev/null
	done
}

setup_iptables_nfq() {
	stop_iptables_nfq
	modprobe iptable_mangle 2>/dev/null
	modprobe xt_NFQUEUE 2>/dev/null
	modprobe xt_statistic 2>/dev/null
	iptables -t mangle -N AIGUARD_MLQOS
	iptables -t mangle -A AIGUARD_MLQOS -j CONNMARK --restore-mark
	iptables -t mangle -A AIGUARD_MLQOS -m mark --mark 0 -j NFQUEUE --queue-num 10 --queue-bypass
	# Re-inspect every 16th packet for sliding-window dynamic reclassification
	iptables -t mangle -A AIGUARD_MLQOS -m statistic --mode nth --every 16 --packet 0 -j NFQUEUE --queue-num 10 --queue-bypass
	iptables -t mangle -A AIGUARD_MLQOS -j CONNMARK --save-mark
	iptables -t mangle -I FORWARD 1 -j AIGUARD_MLQOS
}

stop_all() {
	killall -q ml-qosd ping-guard wifi-ai-guard 2>/dev/null
	usleep 200000 2>/dev/null || true
	killall -9 -q ml-qosd ping-guard wifi-ai-guard 2>/dev/null
	stop_iptables_nfq
	stop_tc_rules
	rm -f /tmp/aiguard_mlqosd.status /tmp/aiguard_pingguard.status /tmp/aiguard_wifiai.status
}

start_all() {
	stop_all

	# In AP mode (sw_mode=3), eth3 is bridged into br0 as a 5th gigabit LAN port (L2 bridge offload).
	# Never attach WAN HTB/IFB shaping or mangle NFQUEUE on eth3 in AP mode; only run wifi-ai-guard!
	if [ "$SW_MODE" != "3" ]; then
		if [ "$MLQOSD_EN" = "1" ] || [ "$PINGG_EN" = "1" ]; then
			setup_tc_hierarchy
		fi

		if [ "$MLQOSD_EN" = "1" ]; then
			setup_iptables_nfq
			/usr/sbin/ml-qosd -q 10 -l "$LAN_IP" -m "$LAN_MASK" -j 1 -w 1 >/dev/null 2>&1 &
		fi

		if [ "$PINGG_EN" = "1" ]; then
			if [ -n "$PING_TARGET" ]; then
				/usr/sbin/ping-guard -w "$WAN_IF" -i ifb0 -d "$MAX_DL" -u "$MAX_UL" -s "$PING_SPIKE" -t "$PING_TARGET" >/dev/null 2>&1 &
			else
				/usr/sbin/ping-guard -w "$WAN_IF" -i ifb0 -d "$MAX_DL" -u "$MAX_UL" -s "$PING_SPIKE" >/dev/null 2>&1 &
			fi
		fi
	fi

	if [ "$WIFIAI_EN" = "1" ]; then
		# Auto-detect 2.4G / 5G interface naming across boards:
		# - Dual-chip (e.g. Redmi AC2100: MT7603E + MT7615N): ra0=2.4G, rai0=5G
		# - Single-chip DBDC (e.g. K2P: MT7615DN): rax0=2.4G, ra0=5G
		# wifi-ai-guard also auto-verifies band via SIOCGIWFREQ ioctl.
		if [ -d /sys/class/net/rai0 ]; then
			WIFI_2G="ra0"
			WIFI_5G="rai0"
		else
			WIFI_2G="rax0"
			WIFI_5G="ra0"
		fi
		/usr/sbin/wifi-ai-guard -2 "$WIFI_2G" -5 "$WIFI_5G" -t "$WIFI_INTV" >/dev/null 2>&1 &
	fi
}

reload_fw() {
	if [ "$SW_MODE" != "3" ] && [ "$MLQOSD_EN" = "1" ]; then
		setup_iptables_nfq
	fi
}

case "$1" in
	start)   start_all ;;
	stop)    stop_all ;;
	restart) start_all ;;
	fw)      reload_fw ;;
	*)       echo "Usage: $0 {start|stop|restart|fw}" ;;
esac
