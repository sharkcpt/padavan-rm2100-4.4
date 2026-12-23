#!/bin/sh

dir_storage="/etc/storage/dropbear"
rsa_key="$dir_storage/rsa_host_key"
ecdsa_key="$dir_storage/ecdsa_host_key"
ed25519_key="$dir_storage/ed25519_host_key"

func_createkeys()
{
	rm -f "$rsa_key" "$ecdsa_key" "$ed25519_key"
	mkdir -p -m 755 "$dir_storage"
	/usr/bin/dropbearkey -t rsa -f "$rsa_key"
	/usr/bin/dropbearkey -t ecdsa -f "$ecdsa_key"
	/usr/bin/dropbearkey -t ed25519 -f "$ed25519_key"
	chmod 600 "$rsa_key" "$ecdsa_key" "$ed25519_key" 2>/dev/null
}

func_ensure_key()
{
	local ktype="$1"
	local kfile="$2"
	if [ ! -s "$kfile" ] || ! /usr/bin/dropbearkey -y -f "$kfile" >/dev/null 2>&1; then
		rm -f "$kfile"
		/usr/bin/dropbearkey -t "$ktype" -f "$kfile"
		chmod 600 "$kfile" 2>/dev/null
	fi
}

func_start()
{
	key_s=""
	key_p="-p 22"

	mkdir -p -m 755 "$dir_storage"

	func_ensure_key rsa "$rsa_key"
	func_ensure_key ecdsa "$ecdsa_key"
	func_ensure_key ed25519 "$ed25519_key"

	if [ -n "$1" ]; then
		key_s="-s"
	fi

	ip6_service="$(nvram get ip6_service)"
	if [ -z "$ip6_service" ]; then
		key_p="-p 0.0.0.0:22"
	fi

	/usr/sbin/dropbear -R -r "$rsa_key" -r "$ecdsa_key" -r "$ed25519_key" $key_p $key_s
}

func_stop()
{
	killall -q dropbear
}

case "$1" in
start)
	func_start "$2"
	;;
stop)
	func_stop
	;;
newkeys)
	func_createkeys
	;;
*)
	echo "Usage: $0 {start|stop|newkeys}"
	exit 1
	;;
esac

exit 0
