#!/bin/sh

filter_aaaa="$(nvram get dhcp_filter_aaa)"
min_ttl="$(nvram get dhcp_min_ttl)"
mkdir -p /etc/storage/dnsmasq
touch /etc/storage/dnsmasq/dnsmasq.conf
if [ "$filter_aaaa" = "1" ]; then
	sed -i '/^filter-aaaa$/d' /etc/storage/dnsmasq/dnsmasq.conf
	echo "filter-aaaa" >> /etc/storage/dnsmasq/dnsmasq.conf
else
	sed -i '/^filter-aaaa$/d' /etc/storage/dnsmasq/dnsmasq.conf
fi
