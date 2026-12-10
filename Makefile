BUILD_TYPE ?= Debug
BUILD_DIR ?= build/$(BUILD_TYPE)
PREFIX ?= /usr/local
JOBS ?= 2
CMAKE_ARGS ?=
PYTHON ?= python3
C_COMPILER ?= clang
CXX_COMPILER ?= clang++
DOCS_BUILD_DIR ?= build/docs
RELEASE_OUTPUT ?= dist
GETMEDIA_SETUP_BUILD_TYPE := $(BUILD_TYPE)
GETMEDIA_JOBS := $(JOBS)
export GETMEDIA_SETUP_BUILD_TYPE GETMEDIA_JOBS
export PROJECT_NAME PROJECT_OWNER REPOSITORY_NAME PROJECT_DESCRIPTION PROJECT_VERSION SYMBOL_PREFIX LIBRARY_NAME CLI_NAME RUST_PACKAGE RUST_SYS_PACKAGE GO_MODULE GO_PACKAGE WITHOUT_RUST WITHOUT_GO WITHOUT_PYTHON DRY_RUN

.PHONY: help setup init configure build test install uninstall clean rebuild clean-deps cache-stats cache-check cache-link-check format format-check check lint benchmark coverage sanitize release version template docs-configure docs docs-check docs-publish docs-c docs-cxx docs-rust docs-go docs-python
help:
	@echo 'Targets: setup init configure build test install uninstall clean rebuild clean-deps cache-stats cache-check cache-link-check format format-check check lint benchmark sanitize coverage release version template docs docs-check docs-publish docs-c docs-cxx docs-rust docs-go docs-python'
	@echo 'Options: BUILD_TYPE=Debug BUILD_DIR=build/Debug PREFIX=/usr/local JOBS=2 CMAKE_ARGS=...'

configure:
	cmake -S . -B "$(BUILD_DIR)" -G Ninja -DCMAKE_BUILD_TYPE="$(BUILD_TYPE)" -DCMAKE_C_COMPILER="$(C_COMPILER)" -DCMAKE_CXX_COMPILER="$(CXX_COMPILER)" $(CMAKE_ARGS)

build: configure
	cmake --build "$(BUILD_DIR)" --parallel "$(JOBS)"

test: build
	ctest --test-dir "$(BUILD_DIR)" --output-on-failure --parallel "$(JOBS)"

install: build
	cmake --install "$(BUILD_DIR)" --prefix "$(PREFIX)"

uninstall:
	$(PYTHON) scripts/uninstall.py --build-dir "$(BUILD_DIR)" --prefix "$(PREFIX)"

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
	clang-tidy -p "$(BUILD_DIR)" src/lib.c src/version.c src/cli/main.cpp

benchmark:
	cmake -S . -B "$(BUILD_DIR)" -G Ninja -DCMAKE_BUILD_TYPE="$(BUILD_TYPE)" -DCMAKE_C_COMPILER="$(C_COMPILER)" -DCMAKE_CXX_COMPILER="$(CXX_COMPILER)" -DGETMEDIA_BUILD_BENCHMARKS=ON $(CMAKE_ARGS)
	cmake --build "$(BUILD_DIR)" --target benchmark --parallel "$(JOBS)"

sanitize:
	cmake --preset asan-ubsan -DGETMEDIA_BUILD_TESTS=ON $(CMAKE_ARGS)
	cmake --build --preset asan-ubsan --parallel "$(JOBS)"
	ctest --preset asan-ubsan --parallel "$(JOBS)"

coverage:
	$(PYTHON) scripts/coverage.py

release:
	$(PYTHON) scripts/package_release.py --output "$(RELEASE_OUTPUT)"
