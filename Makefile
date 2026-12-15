SHELL := /bin/bash

TRACK ?= 6.18
KERNEL_6_18_VER ?= 6.18.68
KERNEL_7_4_VER  ?= 7.4.0

ifeq ($(TRACK),6.18)
  KERNEL_VER := $(KERNEL_6_18_VER)
else ifeq ($(TRACK),7.4)
  KERNEL_VER := $(KERNEL_7_4_VER)
else
  $(error Unsupported TRACK=$(TRACK). Use TRACK=6.18 or TRACK=7.4)
endif

TARBALL_DIR ?= $(abspath ../tarballs)
BUILD_ROOT  ?= $(CURDIR)/build
SRC_DIR     := $(BUILD_ROOT)/linux-$(KERNEL_VER)
OBJ_DIR     := $(BUILD_ROOT)/obj-$(TRACK)
OUT_DIR     := $(CURDIR)/out/$(TRACK)
JOBS        ?= $(shell nproc)

export TRACK KERNEL_VER TARBALL_DIR BUILD_ROOT SRC_DIR OBJ_DIR OUT_DIR JOBS

.PHONY: help check-deps fetch prepare build clean

help:
	@echo "linux-kirin9000c-lts — Pure Linux LTS Kernel Engineering Tree"
	@echo ""
	@echo "Targets:"
	@echo "  make check-deps                  Check host build toolchain"
	@echo "  make fetch        [TRACK=6.18]   Download upstream kernel tarball"
	@echo "  make prepare      [TRACK=6.18]   Unpack source, apply patches/$(TRACK)/, sync drivers/dts"
	@echo "  make build        [TRACK=6.18]   Merge configs and build Image, charlotte-w515x.dtb, modules"
	@echo "  make clean        [TRACK=6.18]   Remove build object & output dirs for TRACK"
	@echo ""
	@echo "Deployment & one-shot boot testing live in the standalone companion repo:"
	@echo "  ../kirin9000c-boot-harness (make arm KERNEL_OUT=$(OUT_DIR))"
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

clean:
	rm -rf "$(OBJ_DIR)" "$(OUT_DIR)"
