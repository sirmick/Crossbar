VERSION=0.1.0

# Flash layout: standard, a 512 KiB image (web updates stage a second copy, so
# need >=1 MiB flash), or LAYOUT=compact, a 252 KiB image that a 512 KiB flash
# can web-update. The addresses are defined once, in layout.h, and read from it
# here through the host C preprocessor.
LAYOUT ?= standard
ifeq ($(LAYOUT),compact)
LAYOUT_DEFS = -DLAYOUT_COMPACT
ifeq ($(RX),managed)
SHARED_SCHEMA := 1
LAYOUT_DEFS += -DOM_RESOURCE
endif
else ifneq ($(LAYOUT),standard)
$(error LAYOUT must be standard or compact)
endif
HOSTCC ?= gcc
# $(call layout_val,NAME): the value of NAME in layout.h, as a decimal number
layout_val = $(shell echo 'v=$(1)' | $(HOSTCC) -E -P -x c $(LAYOUT_DEFS) -include layout.h - | \
	sed -n 's/^v=//p' | { read x; echo $$((x)); })
IMAGESIZE := $(call layout_val,IMAGE_SIZE)
HTML_LOCATION := $(call layout_val,HTML_START)
DEFAULT_CONFIG_LOCATION := $(call layout_val,DEFAULT_CONFIG_START)
CONFIG_LOCATION := $(call layout_val,CONFIG_START)
DEFAULT_CONFIG_ROOM := $(call layout_val,DEFAULT_CONFIG_LEN)
HELP_LOCATION := $(call layout_val,HELP_START)
HELP_END := $(call layout_val,HELP_END)
ifeq ($(filter-out 0,$(IMAGESIZE)),)
$(error could not read the flash layout from layout.h with $(HOSTCC))
endif
# The standard image carries the saved config; a compact one keeps it outside.
CONFIG_IN_IMAGE := $(shell [ $(CONFIG_LOCATION) -lt $(IMAGESIZE) ] && echo 1)

# Startup configuration embedded in the image. Override it to build a specific
# machine with its own configuration: make MACHINE=<name> CONFIG=<file>
CONFIG ?= config.txt

# Web UI languages to keep (space/comma list, e.g. LANGS="en de"); empty = all
# six. English is always kept as the fallback. Trims the image; see the web UI.
LANGS ?=

ifneq ($(strip $(PCB)),)
ifneq ($(strip $(MACHINE)),)
$(error Specify only one of MACHINE or PCB)
endif
MACHINE := GENERIC_$(PCB)
GENERIC_PCB_BUILD := 1
endif

SDCC_TOOLCHAIN = sdcc-$(shell cat sdcc/* | cksum | cut -d' ' -f1)
SDCC_PREFIX = toolchain/$(SDCC_TOOLCHAIN)
ifeq ($(origin CC),default)
SDCC = $(SDCC_PREFIX)/bin/sdcc
CC = $(SDCC)
ASM = $(SDCC_PREFIX)/bin/sdas8051
SDCC_REV := $(shell git log -1 --format=%h -- sdcc 2>/dev/null)
ifneq ($(SDCC_REV),)
ifneq ($(shell git status --porcelain --untracked-files=no -- sdcc 2>/dev/null),)
SDCC_REV := $(SDCC_REV)-dirty
endif
endif
SDCC_BANNER = $(if $(SDCC_REV),sdcc/ at $(SDCC_REV),$(SDCC_TOOLCHAIN)) ($(words $(wildcard sdcc/*.patch)) patches)
else
SDCC_BANNER = system
endif
CC_FLAGS = -mmcs51 -I. -Iom -Imachine -Ihttpd -Iuip
MACHINE_CC_FLAGS =
ASM ?= sdas8051
AFLAGS= -plosgff

SUBDIRS := tools
SUBDIRSCLEAN=$(addsuffix clean,$(SUBDIRS))
MACHINE_REGISTRY = machine/machines.json

# $MACHINE selects a JSON machine description whose friendly_name and PCB
# fields select the PCB source and compiler flags.
# Alternatively, PCB selects a PCB source and gives it a generic machine name.
ifeq ($(GENERIC_PCB_BUILD),1)
	MACHINE_SRC = machine/pcb/$(PCB).c
	FRIENDLY_NAME = GENERIC_PCB
	MACHINE_PCB_NAME = $(PCB)
	MACHINE_LINK_TARGET := $(shell readlink $(MACHINE_SRC) 2>/dev/null)
	ifneq ($(MACHINE_LINK_TARGET),)
		MACHINE_PCB_NAME = $(basename $(notdir $(MACHINE_LINK_TARGET)))
	endif
else ifneq ($(strip $(MACHINE)),)
	MACHINE_DESCRIPTOR = $(MACHINE_REGISTRY)
	ifneq ($(wildcard $(MACHINE_DESCRIPTOR)),)
	FRIENDLY_NAME := $(shell jq -er --arg machine "$(MACHINE)" '[.[] | select(.machine == $$machine)] | if length == 0 then error("MACHINE='$(MACHINE)' has no valid entry in $(MACHINE_DESCRIPTOR)") elif length == 1 then .[0].friendly_name else error("expected exactly one machine entry") end' $(MACHINE_DESCRIPTOR))
	MACHINE_PCB_NAME := $(shell jq -er --arg machine "$(MACHINE)" '[.[] | select(.machine == $$machine)] | if length == 0 then error("MACHINE='$(MACHINE)' has no valid entry in $(MACHINE_DESCRIPTOR)") elif length == 1 then .[0].pcb else error("expected exactly one machine entry") end' $(MACHINE_DESCRIPTOR))
	ifeq ($(strip $(FRIENDLY_NAME)),)
    $(error MACHINE='$(MACHINE)' has no valid entry in $(MACHINE_DESCRIPTOR))
	endif
	MACHINE_SRC = machine/pcb/$(MACHINE_PCB_NAME).c
	else
    $(error Machine registry $(MACHINE_DESCRIPTOR) does not exist)
	endif
else
	MACHINE_SRC =
endif

# The board's boot hook, machine_custom_init(): a short one is the PCB
# source's MACHINE_CUSTOM_INIT(), in the home bank with the board definition;
# a long one is machine/pcb/<PCB>_init.c, banked like the rest (the PoE
# board's); else the empty default, banked.
MACHINE_INIT_DEFAULT := machine/default_machine_init.c
ifneq ($(strip $(MACHINE_SRC)),)
MACHINE_INIT_SRC := $(wildcard machine/pcb/$(MACHINE_PCB_NAME)_init.c)
MACHINE_HAS_CUSTOM_INIT := $(shell grep -q 'MACHINE_CUSTOM_INIT' $(MACHINE_SRC) 2>/dev/null && echo yes)
ifeq ($(MACHINE_INIT_SRC)$(MACHINE_HAS_CUSTOM_INIT),)
	MACHINE_INIT_SRC := $(MACHINE_INIT_DEFAULT)
endif
endif

# PCB information
ifneq ($(strip $(MACHINE_SRC)),)
H := \#
MACHINE_CHIPSET := $(shell sed -n 's/^$Hdefine MACHINE_CHIPSET //p' $(MACHINE_SRC) 2>/dev/null | head -n 1)
else
MACHINE_CHIPSET =
endif
ifneq ($(strip $(MACHINE)),)
ifneq ($(wildcard $(MACHINE_SRC)),)
ifeq ($(strip $(MACHINE_CHIPSET)),)
$(error MACHINE_CHIPSET is missing from $(MACHINE_SRC))
endif
	MACHINE_CC_FLAGS += -DMACHINE_CHIPSET=$(MACHINE_CHIPSET)
ifeq ($(strip $(FRIENDLY_NAME)),)
$(error friendly_name is missing from $(MACHINE_DESCRIPTOR))
endif
	MACHINE_NAME_FLAGS = -DFRIENDLY_NAME='"$(FRIENDLY_NAME)"'
ifneq ($(MACHINE_PCB_NAME),)
	MACHINE_CC_FLAGS += -DMACHINE_PCB_NAME=$(MACHINE_PCB_NAME)
endif
# A board with a PoE controller says so in its PCB source; every source
# needs to know (machine.h, state.sys.poe, the /mdata upload)
ifneq ($(shell grep -q '^#define MACHINE_POE 1' $(MACHINE_SRC) && echo 1),)
	MACHINE_CC_FLAGS += -DMACHINE_POE=1
endif
endif
endif
# Every source is compiled with the board's flags (the loader, the checks);
# its name only the board files, which need it (machine_defs.h)
CC_FLAGS += $(MACHINE_CC_FLAGS)
ifneq ($(DEBUG),)
	CC_FLAGS += -DDEBUG
endif

ifeq ($(CI),1)
	CC_FLAGS += --Werror
endif
CC_FLAGS += $(LAYOUT_DEFS)
# UP_STAGE=n: an upload's stage (httpd.c) holds n bytes, not config_buf's
# all: a test build, its window closes sooner (doc/sched/net.md item 1)
ifneq ($(UP_STAGE),)
CC_FLAGS += -DUP_STAGE_LEN=$(UP_STAGE)
endif

# OM_HELP=0: no help (DESIGN 13), its code and its text compiled out; schedtest
# has none
OM_HELP ?= $(if $(SCHEDTEST),0,1)
CC_FLAGS += -DOM_HELP=$(OM_HELP)
# OM_DBG=0: no debug namespace (DESIGN 9: state.dbg), for release images;
# rtlsim, the bench and the tests need it. schedtest has none
OM_DBG ?= $(if $(SCHEDTEST),0,1)
CC_FLAGS += -DOM_DBG=$(OM_DBG)
# M3EH feasibility only. Keep both profiles out of the normal image path.
ifneq ($(filter 1 sim,$(DIGEST)),)
DIGEST_SUFFIX := -digest-$(DIGEST)
endif
ifneq ($(filter 1 sim routed l2 l2ram routedram dualram managed,$(RX)),)
ifneq ($(DIGEST):$(OM_STRICT),1:1)
$(error RX requires DIGEST=1 OM_STRICT=1)
endif
RX_SUFFIX := -rx$(if $(filter sim routed l2 l2ram routedram dualram managed,$(RX)),-$(RX))
endif
ifneq ($(SAVE),)
ifneq ($(SAVE),sim)
$(error SAVE must be sim or unset)
endif
ifeq ($(RX),l2ram)
SAVE_VERSION := -l2save
else ifeq ($(RX),routedram)
SAVE_VERSION := -rtsave
else ifeq ($(RX),dualram)
SAVE_VERSION := -dualsave
else
$(error SAVE=sim requires RX=l2ram, routedram or dualram)
endif
RX_SUFFIX := $(RX_SUFFIX)-save
CC_FLAGS += -DCONFIG_RX_SAVE_SIM
endif
PROBE_SUFFIX = $(DIGEST_SUFFIX)$(if $(filter 1,$(OM_STRICT)),-strict)$(RX_SUFFIX)
ifdef M4_PROBE
ifneq ($(RX),managed)
$(error M4_PROBE requires RX=managed)
endif
ifeq ($(M4_PROBE),aes)
CC_FLAGS += -DM4_AES
else ifneq ($(filter record link,$(M4_PROBE)),)
CC_FLAGS += -DM4_RECORD
ifeq ($(M4_PROBE),link)
CC_FLAGS += -DM4_LINK
endif
else ifneq ($(M4_PROBE),chacha)
$(error M4_PROBE must be aes, chacha, record or link)
endif
CC_FLAGS += -DM4_PROBE
OUTPUT_PREFIX = sim-only-
PROBE_SUFFIX := $(PROBE_SUFFIX)-probe-$(M4_PROBE)
endif
ifndef BUILDDIR
	BUILDDIR = output/$(MACHINE)$(if $(filter compact,$(LAYOUT)),-compact)$(if $(SHARED_SCHEMA),-schema)$(if $(SCHEDTEST),-schedtest$(if $(ST_NEG),-$(ST_NEG))$(if $(ST_CRASH),-crash$(ST_CRASH)),$(if $(filter 0,$(OM_HELP)),-nohelp)$(if $(filter 0,$(OM_DBG)),-nodbg))$(PROBE_SUFFIX)
endif

CONFIG_STAMP := $(BUILDDIR)/.config
VERSION_HEADER := version.h

GIT_VERSION := $(shell git rev-parse --short HEAD)
ifeq ($(shell git status --porcelain --untracked-files=no),)
else
	GIT_VERSION := $(GIT_VERSION)-dirty
endif

VERSION_EXTENSION = v$(VERSION)-$(GIT_VERSION)$(if $(SHARED_SCHEMA),-s)$(if $(filter routed,$(RX)),-routed$(if $(filter 0,$(OM_HELP)),-nh))$(or $(SAVE_VERSION),$(if $(filter l2 l2ram routedram dualram managed,$(RX)),-$(RX)))
ifdef M4_PROBE
VERSION_EXTENSION = v$(VERSION)-$(GIT_VERSION)-$(if $(filter link,$(M4_PROBE)),m4link,m4test)
endif
FILENAME_EXTENSION = $(if $(SCHEDTEST),schedtest$(if $(ST_NEG),-$(ST_NEG))$(if $(ST_CRASH),-crash$(ST_CRASH))-)$(VERSION_EXTENSION)-$(MACHINE)$(if $(filter compact,$(LAYOUT)),-compact)$(PROBE_SUFFIX)

# Path and file name of the final image. BUILDDIR still holds the intermediate
# objects and tools. OUTPUT_DIR is the destination directory. OUTPUT_PREFIX is
# prepended to the automatic file name (version, git hash and machine);
# OUTPUT_NAME replaces that whole name and takes precedence, so use only one of
# OUTPUT_PREFIX and OUTPUT_NAME. Both refer to OUTPUT_DIR. OUTPUT sets a
# complete path and overrides all three:
# make MACHINE=<name> OUTPUT_DIR=/path/to/firmware
# make MACHINE=<name> OUTPUT_DIR=/path/to/firmware OUTPUT_PREFIX=my-switch-
# make MACHINE=<name> OUTPUT_DIR=/path/to/firmware OUTPUT_NAME=my-switch.bin
# make MACHINE=<name> OUTPUT=/path/to/firmware.bin
OUTPUT_DIR ?= $(BUILDDIR)
OUTPUT_PREFIX ?= rtlplayground-
OUTPUT_NAME ?= $(OUTPUT_PREFIX)$(FILENAME_EXTENSION).bin
OUTPUT ?= $(OUTPUT_DIR)/$(OUTPUT_NAME)

# Deterministic build date: honor SOURCE_DATE_EPOCH, else the HEAD commit date,
# else wall-clock (no-git fallback). Keeps same-commit builds byte-identical
# (BUILD_DATE is baked into the image and covered by the trailing CRC).
SOURCE_DATE_EPOCH ?= $(shell git show -s --format=%ct HEAD 2>/dev/null)
ifeq ($(SOURCE_DATE_EPOCH),)
BUILD_DATE := $(shell date +"%Y-%m-%d %H:%M:%S")
else
BUILD_DATE := $(shell date -u -d @$(SOURCE_DATE_EPOCH) +"%Y-%m-%d %H:%M:%S" 2>/dev/null \
	|| date -u -r $(SOURCE_DATE_EPOCH) +"%Y-%m-%d %H:%M:%S")
endif

# $(MACHINE_DESCRIPTOR), $(MACHINE_SRC) and $(CONFIG) are listed here so an
# unknown $MACHINE, missing PCB source or missing config fails before anything
# else is built, including the tools/ subdirectory.
ifeq ($(strip $(MACHINE)),)
all:
	@echo "ERROR: Specify MACHINE=<name> or PCB=<name>." >&2
	@echo "       See machine/machines.json and machine/pcb/*.c for supported targets." >&2
	@false
else
all: create_build_dir $(VERSION_HEADER) $(MACHINE_DESCRIPTOR) $(MACHINE_SRC) $(CONFIG) $(SUBDIRS) $(OUTPUT)
endif

bank_size:
	tools/bank_occupancy.sh "$(MACHINE)"

# The scheduler test image (doc/sched/testing.md, schedtest/README.md):
# make schedtest MACHINE=... [LAYOUT=compact] [LOADER=1] [ST_NEG=hang|overrun|bad_flash|bad_spec|fall_through]
.PHONY: schedtest
schedtest:
	$(MAKE) SCHEDTEST=1

# schedtest in rtlsim (doc/sched/testing.md layers 2 and 2b): make
# schedtest-sim MACHINE=... LAYOUT=compact [OVS=~/src/ovs-rtlpg]
# [SIM_ARGS=--twice] [NEG_ARGS=...] after make schedtest and make schedtest
# ST_NEG=hang, overrun, bad_flash. schedtest-neg runs layer 2b alone.
# Deterministic; the tests run in parallel (sim_tests.py --jobs).
ST_BUILD ?= output/$(MACHINE)$(if $(filter compact,$(LAYOUT)),-compact)-schedtest
.PHONY: schedtest-sim schedtest-neg
schedtest-sim:	# both layers at once, 2b's output after 2's
	python3 schedtest/sim_neg.py $(ST_BUILD) $(if $(OVS),--ovs $(OVS)) $(filter --twice,$(SIM_ARGS)) $(NEG_ARGS) \
		> $(ST_BUILD)/sim_neg.log 2>&1 & neg=$$!; \
	python3 schedtest/sim_tests.py $(ST_BUILD) $(if $(OVS),--ovs $(OVS)) $(SIM_ARGS); t=$$?; \
	wait $$neg; n=$$?; grep -v '^unmodelled\|^flash busy' $(ST_BUILD)/sim_neg.log; [ $$t = 0 ] && [ $$n = 0 ]
schedtest-neg:
	python3 schedtest/sim_neg.py $(ST_BUILD) $(if $(OVS),--ovs $(OVS)) $(NEG_ARGS)

# The resource gate on a build of $(MACHINE) (doc/sched/memory.md); the 8x
# firmware has a baseline, other boards only get the absolute checks.
GATE_BASELINE = $(wildcard doc/sched/baseline/gate-$(if $(filter KEEPLINK_KP_9000_9XHPML_V1_2,$(MACHINE)),8x,none).json)
.PHONY: gate
gate:
	python3 tools/resource_gate.py $(BUILDDIR) $(if $(GATE_BASELINE),--baseline $(GATE_BASELINE))

# Images for rtlsim's flash tests (github.com/sirmick/ovs-rtlpg): every board
# and layout tools/rtlsim_images.py lists, built one after another (builds
# share files in the tree), then assembled into OUT with its manifest.json.
RTLSIM_BOARDS = SWGT024_V2_0_UNMANAGED AMPCOM_WAM902_SWTG018AS POE_2G040210GSM \
	KEEPLINK_KP_9000_9XHPML_V1_2 MOKERLINK_POE_2G080110GS
RTLSIM_BUILD = output/rtlsim
.PHONY: rtlsim-images
rtlsim-images:
	@test -n "$(OUT)" || { echo "usage: make rtlsim-images OUT=dir" >&2; false; }
	for m in $(RTLSIM_BOARDS); do \
		$(MAKE) MACHINE=$$m BUILDDIR=$(RTLSIM_BUILD)/$$m && \
		$(MAKE) MACHINE=$$m LAYOUT=compact BUILDDIR=$(RTLSIM_BUILD)/$$m-compact || exit 1; \
	done
	python3 tools/rtlsim_images.py $(RTLSIM_BUILD) "$(OUT)"

# Fail if any direct call crosses a code bank (needs a prior build of $MACHINE).
check-banks:
	python3 tools/check_cross_bank.py $(BUILDDIR)

create_build_dir: $(SDCC)
	mkdir -p "$(BUILDDIR)"
	mkdir -p "$(BUILDDIR)/uip"
	mkdir -p "$(BUILDDIR)/httpd"
	mkdir -p "$(BUILDDIR)/machine"
	mkdir -p "$(BUILDDIR)/machine/pcb"
	mkdir -p "$(BUILDDIR)/crypto"

$(MACHINE_REGISTRY):
	@echo "ERROR: machine registry is missing (expected $(MACHINE_REGISTRY))." >&2
	@false

# Machine builds compile the PCB source named in machine/machines.json.
# Generic PCB builds use machine/pcb/<PCB>.c directly.
ifeq ($(GENERIC_PCB_BUILD),1)
$(MACHINE_SRC):
	@echo "ERROR: PCB='$(PCB)' has no source (expected $(MACHINE_SRC))." >&2
	@false
else
ifneq ($(strip $(MACHINE)),)
ifneq ($(strip $(MACHINE_SRC)),)
$(MACHINE_SRC):
	@echo "ERROR: selected machine has no PCB source (expected $(MACHINE_SRC))." >&2
	@echo "       See machine/machines.json and machine/pcb/*.c for supported machines." >&2
	@echo "       Example: make MACHINE=KP_9000_6XHML_X2" >&2
	@false
endif
endif
endif

# Fail with a clear message when CONFIG names a file that does not exist.
$(CONFIG):
	@echo "ERROR: CONFIG='$(CONFIG)' does not exist." >&2
	@echo "       Point CONFIG at a configuration file, or omit it to use config.txt." >&2
	@false

# Keep the selected PCB source first so an invalid $MACHINE value fails early.
SRCS = \
	$(MACHINE_SRC) \
	$(MACHINE_INIT_SRC) \
	machine.c \
	cmd_editor.c \
	con_ring.c \
	frame_tx.c \
	cmd_parser.c \
	dhcp.c \
	html_data.c \
	rtlplayground.c \
	boot0.c \
	update_apply.c \
	boot.c \
	sfp.c \
	dns.c \
	httpd/sessions.c \
	$(if $(filter link,$(M4_PROBE)),agent_m4.c,agent.c) \
	ntp.c \
	syslog.c \
	timer.c \
	udp_apps.c

ifdef RX_SUFFIX
SRCS += config_rx.c
ifeq ($(RX),sim)
CC_FLAGS += -DCONFIG_RX_SIM
else ifneq ($(filter routed l2 l2ram routedram dualram managed,$(RX)),)
ifneq ($(LAYOUT):$(OM_DBG),compact:0)
$(error RX=$(RX) requires LAYOUT=compact OM_DBG=0)
endif
ifneq ($(filter l2ram routedram dualram managed,$(RX)),)
ifneq ($(OM_HELP),0)
$(error RX=$(RX) requires OM_HELP=0)
endif
CC_FLAGS += -DCONFIG_RX_NETRAM
ifeq ($(RX),managed)
CC_FLAGS += -DCONFIG_RX_MANAGED
else
CC_FLAGS += -DCONFIG_RX_SIM
endif
ifneq ($(RX),routedram)
CC_FLAGS += -DCONFIG_RX_L2
endif
ifneq ($(RX),l2ram)
CC_FLAGS += -DCONFIG_RX_ROUTED
endif
else ifeq ($(RX),l2)
ifneq ($(OM_HELP),1)
$(error RX=l2 requires OM_HELP=1)
endif
CC_FLAGS += -DCONFIG_RX_L2
else
CC_FLAGS += -DCONFIG_RX_ROUTED
endif
CC_FLAGS += -DCONFIG_RX_NETWORK -DRX_MACHINE='"$(MACHINE)"'
$(BUILDDIR)/agent.rel $(BUILDDIR)/agent_m4.rel: $(VERSION_HEADER)
endif
endif
ifdef M4_PROBE
SRCS += crypto/probe.c $(if $(filter record link,$(M4_PROBE)),crypto/record.c)
endif
ifdef DIGEST_SUFFIX
SRCS += crypto/digest.c
CC_FLAGS += -DDIGEST_ENABLED$(if $(filter sim,$(DIGEST)), -DDIGEST_SIM)
else
SRCS += crypto/chacha20.c
endif

# RTL837x
SRCS += \
	rtl837x_bandwidth.c \
	rtl837x_cabletest.c \
	rtl837x_flash.c \
	rtl837x_igmp.c \
	rtl837x_init.c \
	rtl837x_nic.c \
	rtl837x_leds.c \
	rtl837x_phy.c \
	rtl837x_pins.c\
	rtl837x_port.c \
	rtl837x_stp.c \
	rtl837x_serdes.c \
	rtl837x_lldp.c \
	rtl837x_lacp.c \
	rtl837x_rldp.c \
	rtl837x_trap.c
SRCS += \
	httpd/httpd.c
SRCS += \
	uip/uip.c \
	uip/uiplib.c \
	uip/uip_arp.c \
	uip/uip-fw.c \
	uip/uip-neighbor.c \
	uip/uip-split.c

# OM_DBG_LEDS=1: the leds dump (the `leds` command; 2.5 KB, one 14 ms step),
# with OM_DBG; off by default, as DEBUG_OBJ had it
OM_DBG_LEDS ?= 0
ifeq ($(OM_DBG)$(OM_DBG_LEDS),11)
CC_FLAGS += -DOM_DBG_LEDS=1
SRCS += rtl837x_leds_dump.c
endif
OBJS = ${SRCS:%.c=$(BUILDDIR)/%.rel}
MACHINE_OBJ = $(BUILDDIR)/$(MACHINE_SRC:.c=.rel)
STARTUP_OBJ = $(BUILDDIR)/rtlplayground.rel
DEPS := ${SRCS:%.c=$(BUILDDIR)/%.d}

# Code banks. These sources stay in the home bank: interrupt handlers and the
# code they call, the flash and update code (it rewrites the banks), the board
# definition and its plain (not __banked) helpers in machine.c, and the
# generated web UI index (html_data names its own bank).
# Every other C source is compiled into the area BANKED, and each build places
# it in BANK1-3 after compiling (tools/place_banks.py, result in
# $(BUILDDIR)/banks.txt): no bank placement in the sources or anywhere else.
RESIDENT_SRCS = $(MACHINE_SRC) machine.c html_data.c rtlplayground.c boot0.c update_apply.c timer.c \
	udp_apps.c rtl837x_flash.c rtl837x_nic.c con_ring.c
# The scheduler test image adds its sources here (make schedtest).
ifneq ($(SCHEDTEST),)
include schedtest/schedtest.mk
endif
include sched.mk
include om/om.mk
include loopflags.mk
BANKED_SRCS = $(filter-out $(RESIDENT_SRCS),$(SRCS))
BANKED_OBJS = $(BANKED_SRCS:%.c=$(BUILDDIR)/%.rel)
RESIDENT_OBJS = $(filter-out $(BANKED_OBJS),$(OBJS))
ASM_OBJS = $(BUILDDIR)/crtbank.rel $(BUILDDIR)/crc16.rel
# The ChaCha probe is the only build using both SHA and the assembly.
ifneq ($(or $(filter chacha record link,$(M4_PROBE)),$(if $(DIGEST_SUFFIX),,1)),)
ASM_OBJS += $(BUILDDIR)/crypto/chacha_8051.rel
endif
# What is linked: every object in SRCS order, a banked one as its placed copy.
LINK_OBJS = $(foreach o,$(OBJS),$(if $(filter $(o),$(BANKED_OBJS)),$(BUILDDIR)/placed/$(patsubst $(BUILDDIR)/%,%,$(o)),$(o))) $(ASM_OBJS)
BANKED_FLAGS = --codeseg BANKED --constseg BANKED
$(BANKED_OBJS): BANK_FLAGS = $(BANKED_FLAGS)
# The first code after a reset, in sector 0 right after the interrupt vectors
# (rtlplayground.c's HOME area, linked before it); see boot0.c.
$(BUILDDIR)/boot0.rel: BANK_FLAGS = --codeseg HOME --constseg HOME
HTML := $(shell find html -name '*.html' -or -name '*.svg' -or -name '*.css' -or -name '*.ico')

# Minified copy of the web UI sources, used as the fileadder input.
# The raw html/ sources stay untouched for development; the minified
# copy is a build artifact under output/.
HTML_MIN := $(BUILDDIR)/html_min
HTML_MIN_LIST := $(BUILDDIR)/html_min.list
HTML_MIN_STAMP := $(BUILDDIR)/html_min.stamp
.PHONY: html_min
html_min: $(HTML_MIN_STAMP)

$(HTML_MIN_LIST): FORCE
	@mkdir -p $(BUILDDIR)
	@echo $(sort $(HTML)) LANGS=$(LANGS) > $@.tmp
	@cmp -s $@.tmp $@ && rm -f $@.tmp || mv $@.tmp $@

# The web UI's schema (DESIGN 14.3), generated in the source tree from schema/
# alone: the same for every board, so one copy serves every BUILDDIR. It goes
# in front of app.js: one file, one gzip stream, no request of its own.
# So it lists state.health and state.con even for a schedtest image, and
# never state.sched (the build's rows); the build's words: none (om_gen.py).
html/schema.js: $(wildcard schema/*.py) schema/registry.txt tools/om_gen.py
	python3 tools/om_gen.py -s schema -x state_dbg.py --js $@

$(HTML_MIN_STAMP): $(HTML) html/app.js $(if $(SHARED_SCHEMA),$(OM_GEN)/gen.stamp html/schema-loader.js,html/schema.js) $(HTML_MIN_LIST) tools/minify.py tools/rjsmin.py tools/filter_langs.py $(if $(wildcard $(HTML_MIN)),,FORCE)
	rm -rf $(HTML_MIN)
	mkdir -p $(HTML_MIN) $(BUILDDIR)/_langs
	@for f in $(HTML); do \
		python3 tools/filter_langs.py "$(LANGS)" $$f $(BUILDDIR)/_langs/$$(basename $$f) && \
		python3 tools/minify.py $(BUILDDIR)/_langs/$$(basename $$f) $(HTML_MIN)/$$(basename $$f) || exit 1; \
	done
	python3 tools/filter_langs.py "$(LANGS)" html/app.js $(BUILDDIR)/_langs/app.js
ifdef SHARED_SCHEMA
	cp $(OM_GEN)/schema.bin $(HTML_MIN)/
	cat $(OM_GEN)/schema-ui.js html/schema-loader.js > $(BUILDDIR)/_langs/bundle.js
	echo 'startUI(function(SCHEMA){' >> $(BUILDDIR)/_langs/bundle.js
	cat $(BUILDDIR)/_langs/app.js >> $(BUILDDIR)/_langs/bundle.js
	echo '});' >> $(BUILDDIR)/_langs/bundle.js
	python3 tools/rjsmin.py < $(BUILDDIR)/_langs/bundle.js > $(HTML_MIN)/app.js
else
	cat html/schema.js $(BUILDDIR)/_langs/app.js | python3 tools/rjsmin.py > $(HTML_MIN)/app.js || exit 1
endif
	@touch $@

# html_data.c is generated in the source tree with the web UI's addresses, so
# it must be regenerated whenever the layout changes, even across BUILDDIRs.
LAYOUT_STAMP := .layout
$(LAYOUT_STAMP): FORCE
	@echo '$(HTML_LOCATION) $(IMAGESIZE) $(HTML_MIN)' | cmp -s - $@ 2>/dev/null || echo '$(HTML_LOCATION) $(IMAGESIZE) $(HTML_MIN)' > $@

html_data.c html_data.h &: $(HTML_MIN_STAMP) $(LAYOUT_STAMP) tools/fileadder.c | tools
	tools/$(BUILDDIR)/fileadder -a $(HTML_LOCATION) -s $(IMAGESIZE) -b BANK1 -z -d $(HTML_MIN) -p html_data

$(VERSION_HEADER): FORCE
	@printf '%s\n' "#ifndef VERSION_H" "#define VERSION_H" \
		"#define VERSION_SW \"$(VERSION_EXTENSION)\"" \
		"#define BUILD_DATE \"$(BUILD_DATE)\"" \
		"#define SDCC_TOOLCHAIN \"$(SDCC_BANNER)\"" \
		"#endif" > $(VERSION_HEADER).tmp
	@cmp -s $(VERSION_HEADER).tmp $(VERSION_HEADER) \
		&& rm -f $(VERSION_HEADER).tmp \
		|| mv $(VERSION_HEADER).tmp $(VERSION_HEADER)

httpd: html_data.h

$(SUBDIRS):
	$(MAKE) -C $@ BUILDDIR=$(BUILDDIR)

clean: $(SUBDIRSCLEAN)
	-rm -f html_data.c html_data.h html/schema.js $(VERSION_HEADER) $(HTML_MIN_LIST) $(HTML_MIN_STAMP) $(LAYOUT_STAMP)
	-if [ -d $(BUILDDIR) ]; then find $(BUILDDIR) -type f ! -name "*.bin" -delete; fi

distclean: $(SUBDIRSCLEAN)
	-rm -f html_data.c html_data.h html/schema.js $(VERSION_HEADER) $(HTML_MIN_LIST) $(HTML_MIN_STAMP) $(LAYOUT_STAMP)
	-rm -rf $(BUILDDIR)
	-rm -rf toolchain

ifneq ($(SDCC),)
$(SDCC):
	@echo "Building the SDCC toolchain; this may take several minutes."
	sh sdcc/build.sh $(abspath $(SDCC_PREFIX))
endif

$(SUBDIRSCLEAN):
	$(MAKE) -C $(@:clean=) clean

# Objects depend on the flags they were built with, through a stamp file that
# is rewritten only when the compiler flags actually change.
CCFLAGS_STAMP := $(BUILDDIR)/.ccflags

.PHONY: FORCE
FORCE:

$(CCFLAGS_STAMP): FORCE | create_build_dir
	@echo '$(CC_FLAGS) $(MACHINE_NAME_FLAGS)' | cmp -s - $@ 2>/dev/null || echo '$(CC_FLAGS) $(MACHINE_NAME_FLAGS)' > $@

# The same for $(CONFIG): its path is stamped so switching to a config file
# older than the image still rebuilds it, while $(CONFIG) itself as a normal
# prerequisite covers edits to the selected file.
$(CONFIG_STAMP): FORCE | create_build_dir
	@echo '$(CONFIG)' | cmp -s - $@ 2>/dev/null || echo '$(CONFIG)' > $@

# OBJ_FLAGS: one object's own flags (loopflags.mk, sched.mk), target-specific
# on the .rel; not CC_FLAGS, which the stamp above would then record in the
# context of whichever object asked for it first.
$(BUILDDIR)/%.rel: %.c $(CCFLAGS_STAMP) | create_build_dir html_data.h
	$(CC) -MMD $(CC_FLAGS) $(BANK_FLAGS) $(OBJ_FLAGS) -o $@ -c $<

ifneq ($(strip $(MACHINE_DESCRIPTOR)),)
$(BUILDDIR)/machine/pcb/$(MACHINE_PCB_NAME).rel: $(MACHINE_DESCRIPTOR)
endif
$(MACHINE_OBJ) $(MACHINE_INIT_SRC:%.c=$(BUILDDIR)/%.rel): OBJ_FLAGS += $(MACHINE_NAME_FLAGS)

$(BUILDDIR)/%.rel: %.asm $(CCFLAGS_STAMP) | create_build_dir
	${ASM} ${AFLAGS} -o $@ $<
#	mv -f $(addprefix $(basename $^), .lst .rel .sym) .

# Place the banked objects into the banks: copies under placed/ for the link.
$(BUILDDIR)/placed.stamp: $(OBJS) $(ASM_OBJS) tools/place_banks.py
	python3 tools/place_banks.py $(BUILDDIR) $(BANKED_OBJS) -- $(RESIDENT_OBJS) $(ASM_OBJS)
	@touch $@

$(BUILDDIR)/rtlplayground.ihx: $(BUILDDIR)/placed.stamp
	$(CC) $(CC_FLAGS) --xram-size 49151 -Wl-bHOME=0x00000 -Wl-bBANK1=0x14000 -Wl-bBANK2=0x24000 -Wl-bBANK3=0x34000 -Wl-r -o $@ \
		$(LINK_OBJS)
	python3 tools/check_linked.py $(BUILDDIR) $(BUILDDIR)/rtlplayground.map || { rm -f $@; exit 1; }
	python3 tools/check_cross_bank.py $(BUILDDIR) || { rm -f $@; exit 1; }

$(BUILDDIR)/rtlplayground.img: $(BUILDDIR)/rtlplayground.ihx
	objcopy --input-target=ihex -O binary $< $@

# The default config sector: the file's path lines as binary records
# (tools/rtlpg_client.py, the schema's IDs); old command text fails the build
DEFAULT_CFG = $(BUILDDIR)/default.cfg
$(DEFAULT_CFG): $(CONFIG) $(CONFIG_STAMP) tools/rtlpg_client.py tools/om_gen.py $(wildcard schema/*.py) schema/registry.txt
	python3 tools/rtlpg_client.py --machine $(MACHINE) default "$(CONFIG)" $@

# The help blob (om.mk) follows the default config in its sector.
HELP_BLOB = $(if $(filter 1,$(OM_HELP)),$(OM_GEN)/help.bin)
LAYOUT_ARGS = --html $(HTML_LOCATION) --default-config $(DEFAULT_CONFIG_LOCATION) --size $(IMAGESIZE) \
	--default-cfg "$(DEFAULT_CFG)" --default-room $(DEFAULT_CONFIG_ROOM) \
	$(if $(SHARED_SCHEMA),--schema-blob "$(OM_GEN)/schema.bin") $(if $(HELP_BLOB),--help-blob "$(HELP_BLOB)") --help-at $(HELP_LOCATION) --help-end $(HELP_END)
$(OUTPUT): $(BUILDDIR)/rtlplayground.img $(DEFAULT_CFG) $(if $(HELP_BLOB),$(OM_GEN)/gen.stamp) | tools
	@mkdir -p "$(dir $@)"
	if [ -e "$@" ]; then rm "$@"; fi
	tools/$(BUILDDIR)/imagebuilder -i $(BUILDDIR)/rtlplayground.img "$@"
	python3 tools/check_layout.py --code "$@" --html-defs html_data.h $(LAYOUT_ARGS)
	# the web data first: fileadder reads it raw (past the default config's
	# sector, on the compact layout) and zeroes that tail after compressing
	tools/$(BUILDDIR)/fileadder -a $(HTML_LOCATION) -s $(IMAGESIZE) -z -d $(HTML_MIN) -b BANK1 "$@"
	tools/$(BUILDDIR)/fileadder -a $(DEFAULT_CONFIG_LOCATION) -s $(IMAGESIZE) -d "$(DEFAULT_CFG)" "$@"
	$(if $(HELP_BLOB),tools/$(BUILDDIR)/fileadder -a $(HELP_LOCATION) -s $(IMAGESIZE) -d "$(HELP_BLOB)" "$@")
	$(if $(CONFIG_IN_IMAGE),tools/$(BUILDDIR)/fileadder -a $(CONFIG_LOCATION) -s $(IMAGESIZE) -d "$(DEFAULT_CFG)" "$@")
	tools/$(BUILDDIR)/crc_calculator -u "$@"
	python3 tools/check_layout.py --image "$@" --html-defs html_data.h $(LAYOUT_ARGS)
	if [ -z "$(SCHEDTEST)$(PROBE_SUFFIX)" ] && [ "$(OUTPUT)" = "$(BUILDDIR)/rtlplayground-$(FILENAME_EXTENSION).bin" ]; then \
		ln -sf $(MACHINE)/rtlplayground-$(FILENAME_EXTENSION).bin "$(BUILDDIR)/../rtlplayground.bin"; \
	fi

# A compact build always builds the loader: the programmer image (-boot), the
# /loader image (-loader) and the install image (-install: the application,
# then the loader, which its upload stages at LDR_STAGE; a board without the
# loader converts to it at the next boot). For a programmer, use -boot.
# LOADER=1 builds the loader and -boot for the standard layout (loader layout 1).
ifndef M4_PROBE
ifneq ($(or $(LOADER),$(filter compact,$(LAYOUT))),)
all: $(BUILDDIR)/rtlplayground-boot-$(FILENAME_EXTENSION).bin
endif
ifeq ($(LAYOUT),compact)
all: $(BUILDDIR)/rtlplayground-install-$(FILENAME_EXTENSION).bin
endif
endif

LOADER_OBJS = $(BUILDDIR)/loader/loader.rel $(BUILDDIR)/loader/net.rel $(BUILDDIR)/loader/loader_alias.rel $(BUILDDIR)/loader/rtl837x_flash.rel

LOADER_HDRS = layout.h loader/layout.h loader/loader.h rtl837x_sfr.h rtl837x_regs.h rtl837x_common.h rtl837x_flash.h

$(BUILDDIR)/loader/%.rel: loader/%.c $(LOADER_HDRS) $(CCFLAGS_STAMP) | create_build_dir
	mkdir -p "$(BUILDDIR)/loader"
	$(CC) $(CC_FLAGS) -o $@ -c $<

$(BUILDDIR)/loader/rtl837x_flash.rel: rtl837x_flash.c $(LOADER_HDRS) $(CCFLAGS_STAMP) | create_build_dir
	mkdir -p "$(BUILDDIR)/loader"
	$(CC) $(CC_FLAGS) -DLDR_BUILD -o $@ -c $<

$(BUILDDIR)/loader/loader.ihx: $(LOADER_OBJS)
	@if grep -E '^ +[0-9A-F]{6} ' $(BUILDDIR)/loader/loader_alias.lst | grep -E '(ljmp|lcall|ajmp|acall)' | grep -vq 'ljmp 0x0000'; then echo "app_start must only use relative jumps"; exit 1; fi
	$(CC) -mmcs51 --xram-size 49151 -Wl-bHOME=0x00000 -Wl-bALIAS=0xb800 -Wl-r -o $@ $^
	python3 tools/check_linked.py $(BUILDDIR) $(BUILDDIR)/loader/loader.map || { rm -f $@; exit 1; }

$(BUILDDIR)/rtlplayground-boot-$(FILENAME_EXTENSION).bin: $(BUILDDIR)/loader/loader.ihx $(BUILDDIR)/rtlplayground-$(FILENAME_EXTENSION).bin tools/bootpack.py tools/layout.py layout.h
	LAYOUT_DEFS="$(LAYOUT_DEFS)" HOSTCC="$(HOSTCC)" python3 tools/bootpack.py $(BUILDDIR)/loader/loader.ihx $(BUILDDIR)/rtlplayground-$(FILENAME_EXTENSION).bin $@ $(BUILDDIR)/rtlplayground-loader-$(FILENAME_EXTENSION).bin

$(BUILDDIR)/rtlplayground-install-$(FILENAME_EXTENSION).bin: $(BUILDDIR)/rtlplayground-boot-$(FILENAME_EXTENSION).bin
	cat $(BUILDDIR)/rtlplayground-$(FILENAME_EXTENSION).bin $(BUILDDIR)/rtlplayground-loader-$(FILENAME_EXTENSION).bin > $@

.PHONY: clean distclean all $(SUBDIRS) $(SUBDIRSCLEAN) create_build_dir
.DELETE_ON_ERROR:

# Every machine description is checked by compiling its selected PCB source.
MACHINE_DEFS := $(shell jq -er 'if type == "array" then .[].machine else error("expected an array") end' $(MACHINE_REGISTRY))

.PHONY: machine_check
machine_check: $(SDCC) $(MACHINE_REGISTRY)
	@mkdir -p $(BUILDDIR)/tmp
	@set -eo pipefail; \
	test -n "$(MACHINE_DEFS)" || { echo "ERROR: No machine entries found in $(MACHINE_REGISTRY)." >&2; exit 1; }; \
	for MACHINE in $(MACHINE_DEFS); \
	do \
	echo "Checking $${MACHINE}"; \
	DESCRIPTION=$(MACHINE_REGISTRY); \
	FRIENDLY_NAME=$$(jq -er --arg machine "$${MACHINE}" '.[] | select(.machine == $$machine) | .friendly_name' $$DESCRIPTION); \
	PCB=$$(jq -er --arg machine "$${MACHINE}" '.[] | select(.machine == $$machine) | .pcb' $$DESCRIPTION); \
	CHIPSET_SOURCE=machine/pcb/$${PCB}.c; \
	CHIPSET=$$(sed -n 's/^#define MACHINE_CHIPSET //p' $$CHIPSET_SOURCE 2>/dev/null | head -n 1); \
	test -n "$$CHIPSET" || { echo "ERROR: $$CHIPSET_SOURCE has no MACHINE_CHIPSET definition." >&2; exit 1; }; \
	$(CC) $(CC_FLAGS) -DMACHINE_CHIPSET=$$CHIPSET "-DFRIENDLY_NAME=\"$$FRIENDLY_NAME\"" -DMACHINE_PCB_NAME=$${PCB} -MMD -o $(BUILDDIR)/tmp/machine_check -c $$CHIPSET_SOURCE; \
	INIT=machine/pcb/$${PCB}_init.c; \
	if [ ! -e $$INIT ]; then INIT=; grep -q 'MACHINE_CUSTOM_INIT(' $$CHIPSET_SOURCE || INIT=$(MACHINE_INIT_DEFAULT); fi; \
	POE=; grep -q '^#define MACHINE_POE 1' $$CHIPSET_SOURCE && POE=-DMACHINE_POE=1; \
	if [ -n "$$INIT" ]; then \
		$(CC) $(CC_FLAGS) $(BANKED_FLAGS) $$POE -DMACHINE_CHIPSET=$$CHIPSET "-DFRIENDLY_NAME=\"$$FRIENDLY_NAME\"" -DMACHINE_PCB_NAME=$${PCB} -MMD -o $(BUILDDIR)/tmp/machine_check -c $$INIT; \
	fi; \
	done
	@rm -rf $(BUILDDIR)/tmp

# The board headers machine/<MACHINE>.h are gone (machine/machines.json):
# a build directory's old .d files that still name one must not stop a build
machine/%.h: ;

-include $(DEPS)
