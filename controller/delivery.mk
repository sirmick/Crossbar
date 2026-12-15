# Isolated daemon tests only. Never install or ship the fixture binary.
.PHONY: test-delivery
test-delivery:
	set -eu; tmp=$$(mktemp -d); trap 'rm -rf -- "$$tmp"' EXIT; \
	mkdir "$$tmp/build"; cp daemon_test.py udp_test.py delivery_test.py "$$tmp/"; \
	$(CC) $(CPPFLAGS) $(CFLAGS) -DDELIVERY_TEST -Os -Wall -Wextra -Werror -std=c11 \
	    rtlpgd.c delivery.c tftp.c delivery-stub.c -o "$$tmp/build/rtlpgd" $(LDFLAGS); \
	for test in delivery_test daemon_test udp_test; do \
	    sudo -n unshare --net python3 -B "$$tmp/$$test.py"; \
	done
