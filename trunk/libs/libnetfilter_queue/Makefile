SRC_NAME=libnetfilter_queue-1.0.5
SRC_URL=https://www.netfilter.org/projects/libnetfilter_queue/files/$(SRC_NAME).tar.bz2

all: download_test extract_test config_test
	$(MAKE) -C $(SRC_NAME)

download_test:
	( if [ ! -f $(SRC_NAME).tar.bz2 ]; then \
		wget -t5 --timeout=20 --no-check-certificate -O $(SRC_NAME).tar.bz2 $(SRC_URL); \
	fi )

extract_test:
	( if [ ! -d $(SRC_NAME) ]; then \
		tar xjf $(SRC_NAME).tar.bz2; \
	fi )

config_test:
	( if [ -f ./config_done ]; then \
		echo "the same configuration"; \
	else \
		make configure && touch config_done; \
	fi )

configure:
	( cd $(SRC_NAME) ; \
	PKG_CONFIG_PATH=$(STAGEDIR)/lib/pkgconfig \
	LIBNFNETLINK_CFLAGS="-I$(STAGEDIR)/include" \
	LIBNFNETLINK_LIBS="-L$(STAGEDIR)/lib -lnfnetlink" \
	LIBMNL_CFLAGS="-I$(STAGEDIR)/include" \
	LIBMNL_LIBS="-L$(STAGEDIR)/lib -lmnl" \
	./configure \
		--prefix=$(STAGEDIR) \
		--enable-static \
		--disable-shared \
		--host=$(HOST_TARGET) \
		--build=$(HOST_BUILD) ; \
	)

clean:
	if [ -f $(SRC_NAME)/Makefile ] ; then \
		$(MAKE) -C $(SRC_NAME) distclean ; \
	fi ; \
	rm -f config_done

install:
	$(MAKE) -C $(SRC_NAME) install DESTDIR=""

romfs:
