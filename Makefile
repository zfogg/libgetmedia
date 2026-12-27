CMAKE_UTILS_BUILD_DIR_LAYOUT := by-type
CMAKE_UTILS_DEFAULT_BUILD_TYPE := Debug
JOBS ?= 2
C_COMPILER ?= clang
CXX_COMPILER ?= clang++
CMAKE_UTILS_EXTRA_CONFIGURE_ARGS = -DCMAKE_C_COMPILER="$(C_COMPILER)" -DCMAKE_CXX_COMPILER="$(CXX_COMPILER)"
CMAKE_UTILS_UNINSTALL_SCRIPT := scripts/uninstall.py

include deps/cmake-utils/make/cmake.mk

DOCS_BUILD_DIR ?= build/docs
RELEASE_OUTPUT ?= dist
GETMEDIA_SETUP_BUILD_TYPE := $(BUILD_TYPE)
GETMEDIA_JOBS := $(JOBS)
export GETMEDIA_SETUP_BUILD_TYPE GETMEDIA_JOBS
export PROJECT_NAME PROJECT_OWNER REPOSITORY_NAME PROJECT_DESCRIPTION PROJECT_VERSION SYMBOL_PREFIX LIBRARY_NAME CLI_NAME RUST_PACKAGE RUST_SYS_PACKAGE GO_MODULE GO_PACKAGE WITHOUT_RUST WITHOUT_GO WITHOUT_PYTHON DRY_RUN

.PHONY: help setup init clean-deps cache-stats cache-check cache-link-check format format-check check lint coverage sanitize release version template docs-configure docs docs-check docs-publish docs-c docs-cxx docs-rust docs-go docs-python

help:
	@echo 'Targets: all help setup init configure reconfigure build test install uninstall clean distclean rebuild clean-deps cache-stats cache-check cache-link-check format format-check check lint sanitize coverage release version template docs docs-check docs-publish docs-c docs-cxx docs-rust docs-go docs-python'
	@echo 'Options: DEBUG=$(DEBUG) RELEASE=$(RELEASE) BUILD_TYPE=$(BUILD_TYPE) BUILD_DIR=$(BUILD_DIR) PREFIX=$(PREFIX) DESTDIR=$(DESTDIR) JOBS=$(JOBS) CMAKE_ARGS=...'

clean-deps:
	"$(CMAKE)" -E rm -rf .cmake-cache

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
	"$(CMAKE)" -S docs -B "$(DOCS_BUILD_DIR)" -G "$(CMAKE_GENERATOR)"

docs docs-check docs-publish docs-c docs-cxx docs-rust docs-go docs-python: docs-configure
	"$(CMAKE)" --build "$(DOCS_BUILD_DIR)" --target $@ --parallel "$(JOBS)"

check: format-check test

version template: configure
	"$(CMAKE)" --build "$(BUILD_DIR)" --target version_header

lint: configure
	clang-tidy -p "$(BUILD_DIR)" src/version.c src/cli/main.cpp

sanitize:
	"$(CMAKE)" --preset asan-ubsan -DGETMEDIA_BUILD_TESTS=ON $(CMAKE_ARGS)
	"$(CMAKE)" --build --preset asan-ubsan --parallel "$(JOBS)"
	ctest --preset asan-ubsan --parallel "$(JOBS)"

coverage:
	$(PYTHON) scripts/coverage.py

release:
	$(PYTHON) scripts/package_release.py --output "$(RELEASE_OUTPUT)"
