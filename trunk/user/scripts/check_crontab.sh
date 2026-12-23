#!/bin/sh
# $1-5: crontab expr, eg: a/1 a a a a
# $6: script name
[ -z "$6" ] && exit 0
mkdir -p /etc/storage/cron/crontabs
chmod 755 /etc/storage/cron /etc/storage/cron/crontabs
CRON_USER="$(nvram get http_username 2>/dev/null)"
[ -z "$CRON_USER" ] && CRON_USER="admin"
CRON_FILE="/etc/storage/cron/crontabs/$CRON_USER"
exp=$(echo "$1 $2 $3 $4 $5" | sed 's/a/\*/g')
if [ ! -f "$CRON_FILE" ] || ! grep -qF "$6" "$CRON_FILE" 2>/dev/null; then
	echo "$exp /usr/bin/$6 > /dev/null 2>&1" >> "$CRON_FILE"
	chmod 600 "$CRON_FILE"
	exit 1
fi
exit 0
