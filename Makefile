BUILD_TYPE ?= Debug
BUILD_DIR ?= build/$(BUILD_TYPE)
CMAKE ?= cmake
JOBS ?= 2
CMAKE_ARGS ?=
PYTHON ?= python3
C_COMPILER ?= clang
CXX_COMPILER ?= clang++
DOCS_BUILD_DIR ?= build/docs
RELEASE_OUTPUT ?= dist

ifeq ($(OS),Windows_NT)
UNAME_S ?= Windows_NT
else
UNAME_S ?= $(shell uname -s)
endif

HOMEBREW_PREFIX_CANDIDATE ?= /opt/homebrew
ifeq ($(UNAME_S),Darwin)
ifneq ($(wildcard $(HOMEBREW_PREFIX_CANDIDATE)),)
DEFAULT_PREFIX := $(HOMEBREW_PREFIX_CANDIDATE)
else
DEFAULT_PREFIX := /usr/local
endif
else
DEFAULT_PREFIX := /usr/local
endif

ifeq ($(origin prefix),command line)
ifneq ($(origin PREFIX),command line)
PREFIX := $(prefix)
endif
endif
ifneq ($(strip $(prefix)),)
PREFIX ?= $(prefix)
endif
PREFIX ?= $(DEFAULT_PREFIX)
ifeq ($(strip $(PREFIX)),)
PREFIX := $(DEFAULT_PREFIX)
endif
DESTDIR ?=

GETMEDIA_SETUP_BUILD_TYPE := $(BUILD_TYPE)
GETMEDIA_JOBS := $(JOBS)
export GETMEDIA_SETUP_BUILD_TYPE GETMEDIA_JOBS
export PROJECT_NAME PROJECT_OWNER REPOSITORY_NAME PROJECT_DESCRIPTION PROJECT_VERSION SYMBOL_PREFIX LIBRARY_NAME CLI_NAME RUST_PACKAGE RUST_SYS_PACKAGE GO_MODULE GO_PACKAGE WITHOUT_RUST WITHOUT_GO WITHOUT_PYTHON DRY_RUN

.DEFAULT_GOAL := all

.PHONY: all help setup init configure build test install uninstall clean rebuild clean-deps cache-stats cache-check cache-link-check format format-check check lint coverage sanitize release version template docs-configure docs docs-check docs-publish docs-c docs-cxx docs-rust docs-go docs-python

all: build

help:
	@echo 'Targets: all help setup init configure build test install uninstall clean rebuild clean-deps cache-stats cache-check cache-link-check format format-check check lint sanitize coverage release version template docs docs-check docs-publish docs-c docs-cxx docs-rust docs-go docs-python'
	@echo 'Options: BUILD_TYPE=$(BUILD_TYPE) BUILD_DIR=$(BUILD_DIR) PREFIX=$(PREFIX) DESTDIR=$(DESTDIR) JOBS=$(JOBS) CMAKE_ARGS=...'

configure:
	"$(CMAKE)" -S . -B "$(BUILD_DIR)" -G Ninja -DCMAKE_BUILD_TYPE="$(BUILD_TYPE)" -DCMAKE_C_COMPILER="$(C_COMPILER)" -DCMAKE_CXX_COMPILER="$(CXX_COMPILER)" -DCMAKE_INSTALL_PREFIX="$(PREFIX)" $(CMAKE_ARGS)

build: configure
	"$(CMAKE)" --build "$(BUILD_DIR)" --parallel "$(JOBS)"

test: build
	ctest --test-dir "$(BUILD_DIR)" --output-on-failure --parallel "$(JOBS)"

ifeq ($(OS),Windows_NT)
install: build
ifneq ($(strip $(DESTDIR)),)
	"$(CMAKE)" -E env "DESTDIR=$(DESTDIR)" "$(CMAKE)" --install "$(BUILD_DIR)" --prefix "$(PREFIX)"
else
	"$(CMAKE)" --install "$(BUILD_DIR)" --prefix "$(PREFIX)"
endif
else
install:
	@set -eu; \
	cmake_bin="$(CMAKE)"; \
	if [ "$(origin CMAKE)" != "command line" ] && [ -f "$(BUILD_DIR)/CMakeCache.txt" ]; then \
		cached_cmake=$$(sed -n 's/^CMAKE_COMMAND:INTERNAL=//p' "$(BUILD_DIR)/CMakeCache.txt" | head -n 1); \
		if [ -n "$$cached_cmake" ] && [ -x "$$cached_cmake" ]; then \
			cmake_bin="$$cached_cmake"; \
		fi; \
	fi; \
	elevated=0; \
	if [ -n "$${SUDO_USER:-}" ] || [ -n "$${DOAS_USER:-}" ]; then \
		elevated=1; \
	elif [ "$$(id -u 2>/dev/null || echo 1)" = "0" ] && [ -f "$(BUILD_DIR)/cmake_install.cmake" ]; then \
		elevated=1; \
	fi; \
	if [ "$$elevated" = "1" ]; then \
		if [ ! -f "$(BUILD_DIR)/cmake_install.cmake" ]; then \
			printf 'Error: %s is not built. Run "make" first, then run "sudo make install".\n' "$(BUILD_DIR)" >&2; \
			exit 1; \
		fi; \
	else \
		$(MAKE) build; \
	fi; \
	if [ -n "$(DESTDIR)" ]; then \
		DESTDIR="$(DESTDIR)" "$$cmake_bin" --install "$(BUILD_DIR)" --prefix "$(PREFIX)"; \
	else \
		"$$cmake_bin" --install "$(BUILD_DIR)" --prefix "$(PREFIX)"; \
	fi; \
	if [ "$$(id -u 2>/dev/null || echo 1)" = "0" ] && [ -n "$${SUDO_UID:-}" ] && [ -n "$${SUDO_GID:-}" ] && [ -f "$(BUILD_DIR)/install_manifest.txt" ]; then \
		chown "$$SUDO_UID:$$SUDO_GID" "$(BUILD_DIR)/install_manifest.txt"; \
	fi
endif

uninstall:
	$(PYTHON) scripts/uninstall.py --build-dir "$(BUILD_DIR)" --prefix "$(PREFIX)" $(if $(strip $(DESTDIR)),--destdir "$(DESTDIR)")

clean:
	cmake -E rm -rf "$(BUILD_DIR)"

rebuild:
	$(MAKE) clean
	$(MAKE) build

clean-deps:
	cmake -E rm -rf .cmake-cache

format:
	dprint fmt --incremental=false

format-check:
	dprint check --incremental=false

cache-stats:
	$(PYTHON) scripts/cache-stats.py

cache-check:
	$(PYTHON) scripts/check-sccache.py
cache-link-check:
	$(PYTHON) scripts/check-link-cache.py
ifeq ($(OS),Windows_NT)
setup:
	powershell -NoProfile -ExecutionPolicy Bypass -File scripts/install-deps.ps1
else
setup:
	sh scripts/install-deps.sh
endif

init:
	$(PYTHON) scripts/init-project.py

docs-configure:
	cmake -S docs -B "$(DOCS_BUILD_DIR)" -G Ninja

docs docs-check docs-publish docs-c docs-cxx docs-rust docs-go docs-python: docs-configure
	cmake --build "$(DOCS_BUILD_DIR)" --target $@ --parallel "$(JOBS)"

check: format-check test

version template: configure
	cmake --build "$(BUILD_DIR)" --target version_header

lint: configure
	clang-tidy -p "$(BUILD_DIR)" src/version.c src/cli/main.cpp

sanitize:
	cmake --preset asan-ubsan -DGETMEDIA_BUILD_TESTS=ON $(CMAKE_ARGS)
	cmake --build --preset asan-ubsan --parallel "$(JOBS)"
	ctest --preset asan-ubsan --parallel "$(JOBS)"

coverage:
	$(PYTHON) scripts/coverage.py

release:
	$(PYTHON) scripts/package_release.py --output "$(RELEASE_OUTPUT)"
