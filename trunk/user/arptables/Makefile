SRC_NAME=arptables-0.0.5
SRC_URL=https://www.netfilter.org/pub/arptables/$(SRC_NAME).tar.gz

THISDIR = $(shell pwd)

all: download_test extract_test
	$(MAKE) -C $(SRC_NAME) \
		CC="$(CC)" \
		AR="$(AR)" \
		COPT_FLAGS="$(CFLAGS) -ffunction-sections -fdata-sections -I$(ROOTDIR)/$(LINUXDIR)/include/uapi -I$(ROOTDIR)/$(LINUXDIR)/include" \
		LDFLAGS="$(LDFLAGS) -Wl,--gc-sections" \
		KERNEL_DIR="$(ROOTDIR)/$(LINUXDIR)" \
		arptables-legacy

download_test:
	( if [ ! -f $(SRC_NAME).tar.gz ]; then \
		wget -t5 --timeout=20 --no-check-certificate -O $(SRC_NAME).tar.gz $(SRC_URL); \
	fi )

extract_test:
	( if [ ! -d $(SRC_NAME) ]; then \
		tar zxf $(SRC_NAME).tar.gz; \
	fi )

clean:
	if [ -f $(SRC_NAME)/Makefile ] ; then \
		$(MAKE) -C $(SRC_NAME) clean ; \
	fi

romfs:
	$(STRIP) $(THISDIR)/$(SRC_NAME)/arptables-legacy
	$(ROMFSINST) $(THISDIR)/$(SRC_NAME)/arptables-legacy /usr/sbin/arptables
	$(ROMFSINST) -p +x $(THISDIR)/$(SRC_NAME)/arptables-save /usr/sbin/arptables-save
	$(ROMFSINST) -p +x $(THISDIR)/$(SRC_NAME)/arptables-restore /usr/sbin/arptables-restore
