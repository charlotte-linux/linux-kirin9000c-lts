SHELL := /bin/bash

TRACK ?= 6.18
KERNEL_6_18_VER ?= 6.18.68
KERNEL_7_3_VER  ?= 7.3.9

ifeq ($(TRACK),6.18)
  KERNEL_VER := $(KERNEL_6_18_VER)
else ifeq ($(TRACK),7.3)
  KERNEL_VER := $(KERNEL_7_3_VER)
else
  $(error Unsupported TRACK=$(TRACK). Use TRACK=6.18 or TRACK=7.3)
endif

TARBALL_DIR ?= $(abspath ../tarballs)
BUILD_ROOT  ?= $(CURDIR)/build
SRC_DIR     := $(BUILD_ROOT)/linux-$(KERNEL_VER)
OBJ_DIR     := $(BUILD_ROOT)/obj-$(TRACK)
OUT_DIR     := $(CURDIR)/out/$(TRACK)
JOBS        ?= $(shell nproc)

export TRACK KERNEL_VER TARBALL_DIR BUILD_ROOT SRC_DIR OBJ_DIR OUT_DIR JOBS

.PHONY: help check-deps fetch prepare build install-test arm-oneshot collect-log clean

help:
	@echo "kirin9000c-mainline engineering Makefile"
	@echo ""
	@echo "Targets:"
	@echo "  make check-deps                  Check host toolchain & boot utilities"
	@echo "  make fetch        [TRACK=6.18|7.3] Download upstream kernel tarball"
	@echo "  make prepare      [TRACK=6.18|7.3] Unpack source, apply patches/$(TRACK)/, sync drivers/dts"
	@echo "  make build        [TRACK=6.18|7.3] Merge configs and build Image, charlotte-w515x.dtb, modules"
	@echo "  make install-test [TRACK=6.18|7.3] Install test kernel & GRUB one-shot harness (unarmed)"
	@echo "  make arm-oneshot  [TRACK=6.18|7.3] Install & arm ONE-SHOT test boot via FAT32 grubenv"
	@echo "  make collect-log                 Inspect /var/log/kirin-mainline/ & pstore/ramoops"
	@echo "  make clean        [TRACK=6.18|7.3] Remove build object dir for TRACK"
	@echo ""
	@echo "Current: TRACK=$(TRACK) KERNEL_VER=$(KERNEL_VER) JOBS=$(JOBS)"

check-deps:
	@./scripts/check-deps.sh

fetch:
	@./scripts/fetch-kernel.sh "$(KERNEL_VER)" "$(TARBALL_DIR)"

prepare: fetch
	@./scripts/prepare-tree.sh "$(TRACK)" "$(KERNEL_VER)" "$(TARBALL_DIR)" "$(SRC_DIR)"

build:
	@./scripts/build-kernel.sh "$(TRACK)" "$(SRC_DIR)" "$(OBJ_DIR)" "$(OUT_DIR)" "$(JOBS)"

install-test:
	@sudo ./scripts/install-oneshot.sh "$(TRACK)"

arm-oneshot:
	@sudo ./scripts/install-oneshot.sh "$(TRACK)" --arm

collect-log:
	@./scripts/collect-bootlog.sh

clean:
	rm -rf "$(OBJ_DIR)" "$(OUT_DIR)"
