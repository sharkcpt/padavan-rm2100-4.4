SRC_VER=9.1.0900
SRC_NAME=vim-$(SRC_VER)
SRC_URL=https://github.com/vim/vim/archive/refs/tags/v$(SRC_VER).tar.gz

THISDIR = $(shell pwd)

CFLAGS += -ffunction-sections -fdata-sections -I$(STAGEDIR)/include -I$(STAGEDIR)/include/ncursesw
LDFLAGS += -Wl,--gc-sections -L$(STAGEDIR)/lib

all: download_test extract_test config_test
	$(MAKE) -C $(SRC_NAME)/src auto/osdef.h
	sed -i '/\(tgetent\|tgetnum\|tgetflag\|tgoto\|tputs\)/d' $(SRC_NAME)/src/auto/osdef.h
	$(MAKE) -j$(HOST_NCPU) -C $(SRC_NAME)/src vim

download_test:
	( if [ ! -f $(SRC_NAME).tar.gz ]; then \
		wget -t5 --timeout=20 --no-check-certificate -O $(SRC_NAME).tar.gz $(SRC_URL); \
	fi )

extract_test:
	( if [ ! -d $(SRC_NAME) ]; then \
		tar zxf $(SRC_NAME).tar.gz; \
	fi )

config_test:
	( if [ -f ./config_done ]; then \
		echo "the same configuration"; \
	else \
		make configure && touch config_done; \
	fi )

configure:
	( cd $(SRC_NAME) ; \
	vim_cv_toupper_broken=no \
	vim_cv_terminfo=yes \
	vim_cv_tgetent=zero \
	vim_cv_tty_group=world \
	vim_cv_tty_mode=0620 \
	vim_cv_getcwd_broken=no \
	vim_cv_stat_ignores_slash=no \
	vim_cv_memmove_handles_overlap=yes \
	ac_cv_sizeof_int=4 \
	ac_cv_small_wchar_t=no \
	./configure \
		--prefix=/usr \
		--host=$(HOST_TARGET) \
		--build=$(HOST_BUILD) \
		--with-features=tiny \
		--enable-multibyte \
		--disable-gui \
		--without-x \
		--disable-nls \
		--disable-gpm \
		--disable-sysmouse \
		--disable-selinux \
		--disable-smack \
		--disable-acl \
		--disable-netbeans \
		--disable-channel \
		--disable-terminal \
		--disable-rightleft \
		--disable-arabic \
		--disable-farsi \
		--disable-canberra \
		--disable-libsodium \
		--with-tlib=ncursesw \
		--with-compiledby="Padavan-K2P" ; \
	)

clean:
	if [ -f $(SRC_NAME)/src/Makefile ] ; then \
		$(MAKE) -C $(SRC_NAME)/src distclean ; \
	fi ; \
	rm -f config_done

romfs:
	$(STRIP) $(THISDIR)/$(SRC_NAME)/src/vim
	$(ROMFSINST) $(THISDIR)/$(SRC_NAME)/src/vim /usr/bin/vim
