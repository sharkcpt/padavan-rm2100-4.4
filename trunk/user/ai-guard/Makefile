THISDIR = $(shell pwd)

CFLAGS  += -Wall -O2 -ffunction-sections -fdata-sections -I$(STAGEDIR)/include
LDFLAGS += -Wl,--gc-sections -L$(STAGEDIR)/lib

NFQ_LIBS = -lnetfilter_queue -lnfnetlink -lmnl

BINS = ml-qosd ping-guard wifi-ai-guard

all: $(BINS)

ml-qosd: ml_qosd.c
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS) $(NFQ_LIBS)

ping-guard: ping_guard.c
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS) -lm

wifi-ai-guard: wifi_ai_guard.c
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS) -lm

clean:
	rm -f $(BINS) *.o

romfs:
	$(STRIP) ml-qosd ping-guard wifi-ai-guard
	$(ROMFSINST) $(THISDIR)/ml-qosd /usr/sbin/ml-qosd
	$(ROMFSINST) $(THISDIR)/ping-guard /usr/sbin/ping-guard
	$(ROMFSINST) $(THISDIR)/wifi-ai-guard /usr/sbin/wifi-ai-guard
	$(ROMFSINST) -p +x $(THISDIR)/ai_guard.sh /usr/bin/ai_guard.sh
