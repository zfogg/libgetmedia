#!/bin/sh
set -eu
hooks=1
with_go=0
ci=false
if [ "${CI:-}" = true ]; then
	ci=true
	hooks=0
fi
for arg in "$@"; do
	case "$arg" in
	--no-hooks) hooks=0 ;;
	--with-go) with_go=1 ;;
	--noninteractive) ;;
	linux | macos | windows) ;;
	*)
		printf 'Unknown setup option: %s\n' "$arg" >&2
		exit 2
		;;
	esac
done
if $ci; then
	: "${GETMEDIA_SETUP_BUILD_TYPE:=Release}"
	export GETMEDIA_SETUP_BUILD_TYPE
	if ! command -v cmake >/dev/null 2>&1 || ! command -v ninja >/dev/null 2>&1 || ! command -v uv >/dev/null 2>&1 ||
		! python3 -c 'import re,subprocess; s=subprocess.check_output(["cmake","--version"],text=True); m=re.search(r"cmake version (\d+)\.(\d+)",s); raise SystemExit(0 if m and tuple(map(int,m.groups())) >= (4,5) else 1)'; then
		ci_bin=$(python3 scripts/install-ci-tools.py)
		export PATH="$ci_bin:$PATH"
	fi
	if [ -z "${RECAST_LLVM_DEV_ROOT:-}" ]; then
		case "$(uname -s)" in
		Linux)
			if ! command -v llvm-config-20 >/dev/null 2>&1 || [ ! -f /usr/lib/llvm-20/include/clang-c/Index.h ]; then
				sudo apt-get update
				sudo apt-get install -y llvm-20-dev libclang-20-dev
			fi
			RECAST_LLVM_DEV_ROOT=/usr/lib/llvm-20
			;;
		Darwin)
			brew list llvm >/dev/null 2>&1 || brew install llvm
			RECAST_LLVM_DEV_ROOT=$(brew --prefix llvm)
			;;
		esac
		if [ -n "${RECAST_LLVM_DEV_ROOT:-}" ]; then
			export RECAST_LLVM_DEV_ROOT
			if [ -n "${GITHUB_ENV:-}" ]; then printf 'RECAST_LLVM_DEV_ROOT=%s\n' "$RECAST_LLVM_DEV_ROOT" >>"$GITHUB_ENV"; fi
		fi
	fi
fi
if $ci; then
	case "$(uname -s)" in
	Linux)
		if ! pkg-config --exists 'libcurl >= 7.85.0' 'libuv >= 1.34.0' libxml-2.0 libsecret-1 libcrypto; then
			sudo apt-get update
			sudo apt-get install -y pkg-config libcurl4-openssl-dev libuv1-dev libxml2-dev libsecret-1-dev libssl-dev
		fi
		;;
	Darwin)
		for package in curl libuv libxml2 pkgconf; do brew list "$package" >/dev/null 2>&1 || brew install "$package"; done
		PKG_CONFIG_PATH="$(brew --prefix curl)/lib/pkgconfig:$(brew --prefix libuv)/lib/pkgconfig:$(brew --prefix libxml2)/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
		export PKG_CONFIG_PATH
		if [ -n "${GITHUB_ENV:-}" ]; then printf 'PKG_CONFIG_PATH=%s\n' "$PKG_CONFIG_PATH" >>"$GITHUB_ENV"; fi
		;;
	esac
fi
pkg_config=${PKG_CONFIG:-pkg-config}
if ! command -v "$pkg_config" >/dev/null 2>&1 || ! "$pkg_config" --exists 'libcurl >= 7.85.0' 'libuv >= 1.34.0' libxml-2.0; then
	printf '%s\n' 'Install pkg-config, libcurl, libuv and libxml2 development packages and set PKG_CONFIG_PATH.' >&2
	exit 1
fi
for tool in git cmake ninja clang clang++ python3; do
	if ! command -v "$tool" >/dev/null 2>&1; then
		printf 'Required tool not found: %s. Install it with your platform package manager.\n' "$tool" >&2
		exit 1
	fi
done
if [ -z "${RAPLACE_EXECUTABLE:-}" ] && ! command -v cargo >/dev/null 2>&1; then
	printf '%s\n' 'Cargo is required to bootstrap Raplace; alternatively set RAPLACE_EXECUTABLE.' >&2
	exit 1
fi
if [ "$with_go" = 1 ]; then
	for tool in go; do
		if ! command -v "$tool" >/dev/null 2>&1; then
			printf 'Required for the Go binding: %s. Install it or remove the Go binding.\n' "$tool" >&2
			exit 1
		fi
	done
fi
if ! $ci && ! command -v dprint >/dev/null 2>&1; then
	printf '%s\n' 'Required tool not found: dprint. Install it with your platform package manager.' >&2
	exit 1
fi
git submodule init
git submodule update
cmake -P scripts/bootstrap-raplace.cmake
if [ "$hooks" = 1 ]; then sh scripts/install-git-hooks.sh; fi
cmake --version
clang --version
