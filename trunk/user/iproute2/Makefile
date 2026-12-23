SRC_NAME=iproute2-5.12.0

THISDIR = $(shell pwd)

all:
	$(MAKE) -C $(SRC_NAME) V=1

clean:
	$(MAKE) -C $(SRC_NAME) clean

romfs:
	$(ROMFSINST) -p 0755 $(THISDIR)/$(SRC_NAME)/ip/ip /bin/ip
ifneq ($(filter y,$(CONFIG_FIRMWARE_INCLUDE_SQM) $(CONFIG_FIRMWARE_INCLUDE_AIGUARD)),)
	$(ROMFSINST) -p 0755 $(THISDIR)/$(SRC_NAME)/tc/tc /bin/tc
endif
