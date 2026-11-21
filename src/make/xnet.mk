GATEWAY:=192.168.2.1
# Since Linux 6.18.61, attaching to a persistent tap without CAP_NET_ADMIN is
# only allowed when the device owner matches the caller (tun_permitted()).
# Recording the owner here lets qemu attach without root.
TAP_OWNER:=$(shell id -un)


net:
	if ! ip link show tap0 &> /dev/null ; then \
		sudo ip tuntap add dev tap0 mode tap user $(TAP_OWNER) ; \
		sudo ip link set tap0 up ; \
		sudo ip addr add $(GATEWAY)/24 dev tap0 ; \
		sudo sysctl -w net.ipv4.ip_forward=1 ; \
		sudo iptables -t nat -A POSTROUTING -s $(GATEWAY)/24 -j MASQUERADE ; \
		sudo iptables -A FORWARD -i tap0 -j ACCEPT ; \
		sudo iptables -A FORWARD -o tap0 -m state --state RELATED,ESTABLISHED -j ACCEPT ; \
	fi

net-reset:
	sudo ip tuntap del dev tap0 mode tap || true

