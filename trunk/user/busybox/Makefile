SRC_NAME=busybox-1.37.0

all:
	yes "" | $(MAKE) -C $(SRC_NAME) oldconfig
	$(MAKE) -j$(HOST_NCPU) -C $(SRC_NAME)

clean:
	$(MAKE) -C $(SRC_NAME) distclean

romfs:
	$(MAKE) -C $(SRC_NAME) CONFIG_PREFIX=$(ROMFSDIR) install
