SHELL := /bin/bash

TRACK ?= 6.18
KERNEL_6_18_VER ?= 6.18.68
DTB ?= charlotte-w515x.dtb
BOOT_DIR ?= /boot

ifeq ($(TRACK),6.18)
  KERNEL_VER := $(KERNEL_6_18_VER)
else
  $(error Unsupported TRACK=$(TRACK). Currently supported: TRACK=6.18)
endif

TARBALL_DIR ?= $(abspath ../tarballs)
BUILD_ROOT  ?= $(CURDIR)/build
SRC_DIR     := $(BUILD_ROOT)/linux-$(KERNEL_VER)
OBJ_DIR     := $(BUILD_ROOT)/obj-$(TRACK)
OUT_DIR     := $(CURDIR)/out/$(TRACK)
JOBS        ?= $(shell nproc)

export TRACK KERNEL_VER DTB BOOT_DIR TARBALL_DIR BUILD_ROOT SRC_DIR OBJ_DIR OUT_DIR JOBS

.PHONY: help check-deps fetch prepare build install packages clean

help:
	@echo "linux-kirin9000c-lts — Pure Linux LTS Kernel Engineering Tree"
	@echo ""
	@echo "Targets:"
	@echo "  make check-deps                         Check host build toolchain"
	@echo "  make fetch        [TRACK=6.18]          Download upstream kernel tarball"
	@echo "  make prepare      [TRACK=6.18]          Unpack source and apply patches/$(TRACK)/"
	@echo "  make build        [DTB=...]             Merge configs and build Image, DTBs, modules"
	@echo "  sudo make install [BOOT_DIR=/boot]      Install kernel, DTB, modules, and initramfs"
	@echo "                    [UPDATE_GRUB=1]       (optional: also regenerate GRUB config)"
	@echo "  make packages     [HVGR_KO=path]        Build RPM, DEB, and Arch Linux packages into dist/"
	@echo "  make clean        [TRACK=6.18]          Remove build object & output dirs for TRACK"
	@echo ""
	@echo "For serial-free one-shot test booting on dual-boot machines, see:"
	@echo "  ../kirin9000c-boot-harness"
	@echo ""
	@echo "Current: TRACK=$(TRACK) KERNEL_VER=$(KERNEL_VER) DTB=$(DTB) JOBS=$(JOBS)"

check-deps:
	@./scripts/check-deps.sh

fetch:
	@./scripts/fetch-kernel.sh "$(KERNEL_VER)" "$(TARBALL_DIR)"

prepare: fetch
	@./scripts/prepare-tree.sh "$(TRACK)" "$(KERNEL_VER)" "$(TARBALL_DIR)" "$(SRC_DIR)"

build:
	@./scripts/build-kernel.sh "$(TRACK)" "$(SRC_DIR)" "$(OBJ_DIR)" "$(OUT_DIR)" "$(JOBS)"

install:
	@./scripts/install-kernel.sh "$(TRACK)" "$(SRC_DIR)" "$(OBJ_DIR)" "$(OUT_DIR)"

packages:
	@OUT_DIR="$(OUT_DIR)" ./packaging/build-packages.sh

clean:
	rm -rf "$(OBJ_DIR)" "$(OUT_DIR)"
