# mdv build shortcuts — a thin wrapper around CMake so you don't have to
# remember the flags. Everything here you could also type out with cmake.
#
# We use the Ninja generator: it parallelizes automatically (no -j needed) and
# does fast incremental rebuilds. Ninja is "single-config", so the build type
# (Debug vs Release) is fixed when you *configure* — hence Debug and Release
# get their own directories and coexist.
#
# A build dir can't switch generators in place; if you ever see a CMake
# "generator mismatch" error, run `make distclean` once and rebuild.
#
# KSyntaxHighlighting comes from the system package manager on Linux and is
# fetched and built by CMake on Windows. If yours lives somewhere else, tell
# the build where by passing its prefix:
#
#     make PREFIX_PATH=/opt/kf6 build
#
# Several prefixes (say, your own Qt as well) are separated with ";", as
# CMake expects; quote the whole value so your shell doesn't split it:
#
#     make PREFIX_PATH="$HOME/Qt/6.11.3/gcc_64;$HOME/kf6" build
#
# See DEVELOPMENT.md for the per-platform install steps, and its section
# "A distro without Qt 6.10 or KF6" for building those prefixes.

DEV_DIR     := build
RELEASE_DIR := build-release
BENCH_DIR   := build-benchmark
MEM_DIR     := build-memcheck
DIST_DIR    := dist
PREFIX      ?= $(HOME)/.local

# Optional dependency prefix. When set, it's handed to CMake as
# CMAKE_PREFIX_PATH so find_package() can locate KSyntaxHighlighting. Empty by
# default: the system package manager (Linux) or CMake itself (Windows)
# already provides it. Quoted, because CMake separates prefixes with ";",
# which the shell would otherwise take as the end of the cmake command.
PREFIX_PATH ?=
PREFIX_FLAG := $(if $(PREFIX_PATH),"-DCMAKE_PREFIX_PATH=$(PREFIX_PATH)",)

# Windows produces mdv.exe; everywhere else it's just mdv. GNU Make sets OS to
# Windows_NT on Windows, which is how we tell the `run` target where to look.
# The same host detection picks which packaging include to pull in (bottom of
# this file) — one file per OS so the dist logic stays out of the way here.
# On macOS the binary sits inside the app bundle, so EXE carries that path.
ifeq ($(OS),Windows_NT)
EXE := .exe
DIST_INCLUDE := Makefile.dist.windows
else ifeq ($(shell uname -s),Darwin)
EXE := .app/Contents/MacOS/mdv
DIST_INCLUDE := Makefile.dist.macos
else
EXE :=
DIST_INCLUDE := Makefile.dist.linux
endif

.PHONY: all build release run test benchmark memcheck install uninstall clean distclean clear-ccache \
        format format-check theme-check tidy clazy lint

# `make` on its own gives you a dev build.
all: build

# Reconfigure trigger: we re-run the cmake configure step in either of two
# cases — (a) the build dir hasn't been configured yet (no build.ninja), or
# (b) the user passed a configure-affecting flag on the command line, in
# which case we MUST honor it rather than silently using the cached value.
# `$(origin VAR)` returns "command line" only for `make VAR=… target`,
# not for ambient env vars or defaults, which is exactly the signal we want:
# an explicit override on this invocation. Add PREFIX_PATH-equivalents to this
# list when introducing new user-facing knobs.
_CMD_LINE_OVERRIDES := $(filter command line,$(origin PREFIX_PATH))
_DEV_NEEDS_CONFIGURE := $(or $(_CMD_LINE_OVERRIDES),$(if $(wildcard $(DEV_DIR)/build.ninja),,1))
_REL_NEEDS_CONFIGURE := $(or $(_CMD_LINE_OVERRIDES),$(if $(wildcard $(RELEASE_DIR)/build.ninja),,1))
_BENCH_NEEDS_CONFIGURE := $(or $(_CMD_LINE_OVERRIDES),$(if $(wildcard $(BENCH_DIR)/build.ninja),,1))
_MEM_NEEDS_CONFIGURE := $(or $(_CMD_LINE_OVERRIDES),$(if $(wildcard $(MEM_DIR)/build.ninja),,1))

# OS-specific include (bottom of this file) may append extra -D flags to the
# release configure via this hook — e.g. Makefile.dist.windows sets
# MDV_PACKAGE_OUTPUT_DIR here so the single release configure bakes it in,
# avoiding a second reconfigure (and the ninja relink cascade it would cause)
# when `make windows` later runs the packaging target.
RELEASE_CMAKE_EXTRA ?=

# Dev build (build/): no optimization, debug symbols, assertions on.
# CMAKE_EXPORT_COMPILE_COMMANDS writes build/compile_commands.json so
# clangd / Qt Creator can resolve Qt + KSyntaxHighlighting includes.
#
# We skip the `cmake -S . -B …` (configure) step when the build dir is already
# configured AND no configure-affecting flag was overridden on the command
# line. Once build.ninja exists, `cmake --build` calls ninja directly, and
# ninja's RERUN_CMAKE rule self-reconfigures whenever any tracked
# CMakeLists.txt / .cmake file changes — so subsequent `make`s are no-ops when
# nothing's changed. Re-invoking configure unconditionally would re-touch
# enough metadata in the FetchContent'd KSH tree to make ninja re-run the
# katehighlightingindexer, which cascades into a relink of everything.
#
# The gate uses Make's built-in $(wildcard …) — evaluated at Makefile parse
# time, no shell involved — so it works identically whether make's shell is sh
# (Linux, or PowerShell+sh-on-PATH on Windows) or cmd.exe (Windows
# default). An earlier `test -f … ||` version silently failed open on cmd,
# since cmd has no `test` builtin and treated its absence as "false" — running
# the configure every time, which was the whole problem we set out to fix.
build:
ifneq (,$(_DEV_NEEDS_CONFIGURE))
	cmake -S . -B $(DEV_DIR) -G Ninja -DCMAKE_BUILD_TYPE=Debug $(PREFIX_FLAG) -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
endif
	cmake --build $(DEV_DIR)

# Release build (build-release/): optimized, assertions off. What you ship.
# Same one-shot-configure pattern as `build` above — see the comment there.
# $(RELEASE_CMAKE_EXTRA) is the OS-include hook for packaging flags.
release:
ifneq (,$(_REL_NEEDS_CONFIGURE))
	cmake -S . -B $(RELEASE_DIR) -G Ninja -DCMAKE_BUILD_TYPE=Release $(PREFIX_FLAG) $(RELEASE_CMAKE_EXTRA)
endif
	cmake --build $(RELEASE_DIR)

# Build the dev binary if needed, then launch it.
run: build
	$(DEV_DIR)/mdv$(EXE)

# Build, then run the test suite (tests/). Headless: no windows appear, and it
# never touches your real settings or themes. Prints one line per test file,
# plus the details of anything that failed. `make test V=1` lists every case.
test: build
	ctest --test-dir $(DEV_DIR) --output-on-failure --no-tests=error $(if $(V),--verbose,)

# Build mdv optimized, then time what a reader waits for: opening, reloading,
# restyling, closing. Takes about a minute, and is best run with nothing else
# going on.
#
#     make benchmark                      # print a table
#     make benchmark SAVE=old.txt         # and keep the numbers
#     make benchmark COMPARE=old.txt      # next to the ones kept earlier
benchmark: export MDV_COMMIT = $(shell git describe --tags --always --dirty)
benchmark:
ifneq (,$(_BENCH_NEEDS_CONFIGURE))
	cmake -S . -B $(BENCH_DIR) -G Ninja -DCMAKE_BUILD_TYPE=Release $(PREFIX_FLAG) -DMDV_BUILD_BENCHMARK=ON
endif
	cmake --build $(BENCH_DIR) --target mdv_benchmark
	$(BENCH_DIR)/mdv_benchmark$(if $(filter Windows_NT,$(OS)),.exe) $(if $(SAVE),--save "$(SAVE)") $(if $(COMPARE),--compare "$(COMPARE)")

# Run the test suite in a build that watches every use of memory, and fails on
# any that is wrong: used after being freed, read past its end, or never freed.
# Needs clang. On Windows that is MSYS2's, with its own Qt, and everything below
# runs with its folder first on PATH: the programs pick up their DLLs there.
# Clang can't look for memory that is never freed on Windows.
ifeq ($(OS),Windows_NT)
CLANG64 ?= C:/msys64/clang64
MEM_CMAKE := $(CLANG64)/bin/cmake.exe
MEM_CTEST := $(CLANG64)/bin/ctest.exe
MEM_RUN := $(MEM_CMAKE) -E env --modify PATH=path_list_prepend:$(CLANG64)/bin
else
MEM_CMAKE := cmake
MEM_CTEST := ctest
MEM_RUN :=
endif

memcheck:
ifeq ($(OS),Windows_NT)
ifeq (,$(wildcard $(CLANG64)/bin/clang++.exe))
	$(error make memcheck needs MSYS2's clang in $(CLANG64). DEVELOPMENT.md, "Checking memory", lists what to install)
endif
endif
ifneq (,$(_MEM_NEEDS_CONFIGURE))
	$(MEM_RUN) $(MEM_CMAKE) -S . -B $(MEM_DIR) -G Ninja -DCMAKE_BUILD_TYPE=Debug $(PREFIX_FLAG) -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DMDV_SANITIZE=ON
endif
	$(MEM_RUN) $(MEM_CMAKE) --build $(MEM_DIR)
	$(MEM_RUN) $(MEM_CTEST) --test-dir $(MEM_DIR) --output-on-failure --no-tests=error $(if $(V),--verbose,)

# Install the release build to PREFIX (default ~/.local) via the install()
# rules in CMakeLists.txt — the binary, the .desktop file, and the icon.
#
# Two dev-only post-install fixups (packages handle both themselves, so the
# shipped .desktop and CPack are left untouched):
#   1. ~/.local/bin usually isn't on the GUI session's PATH, so a menu click on
#      a bare `Exec=mdv` finds nothing. Rewrite Exec to the absolute path for
#      this prefix. (A package installs to /usr/bin, already on PATH, so its
#      Exec=mdv is fine.)
#   2. Refresh the desktop/menu caches so the entry appears and launches without
#      a relog. Guarded with `-`/command -v so they no-op off-KDE or where the
#      tools are missing.
install: release
	cmake --install $(RELEASE_DIR) --prefix $(PREFIX)
	-test -f "$(PREFIX)/share/applications/dev.gesslar.mdv.desktop" && sed -i 's|^Exec=mdv |Exec=$(PREFIX)/bin/mdv |' "$(PREFIX)/share/applications/dev.gesslar.mdv.desktop"
	-command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database "$(PREFIX)/share/applications"
	-command -v kbuildsycoca6 >/dev/null 2>&1 && kbuildsycoca6

# Reverse the install by replaying the manifest CMake wrote during `make
# install`. No PREFIX needed here — the manifest holds absolute paths.
# Refresh the caches afterwards so the removed entry drops out of the menu.
uninstall:
	cmake -DMANIFEST=$(RELEASE_DIR)/install_manifest.txt -P cmake/cmake_uninstall.cmake
	-command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database "$(PREFIX)/share/applications"
	-command -v kbuildsycoca6 >/dev/null 2>&1 && kbuildsycoca6

# Remove compiled objects but keep the configured dev directory.
clean:
	cmake --build $(DEV_DIR) --target clean

# Clear only compiler cache entries in the mdv namespace.
clear-ccache:
	ccache --evict-namespace mdv

# Remove every build directory and the packaging output.
distclean:
	cmake -E rm -rf $(DEV_DIR) $(RELEASE_DIR) $(BENCH_DIR) $(MEM_DIR) $(DIST_DIR)

# Linting & formatting. Three layers, all over our own code only (Qt and
# KSyntaxHighlighting headers are never touched). format and format-check
# cover src/ and tests/; tidy and clazy cover src/:
#   format        rewrite sources to .clang-format  (the formatter)
#   format-check  report drift without writing       (CI-friendly)
#   theme-check   every bundled theme's text reaches WCAG AA contrast
#   tidy          clang-tidy: general C++ analysis    (reads .clang-tidy)
#   clazy         clazy: Qt-specific analysis
#   lint          format-check + theme-check + tidy + clazy (run the lot)
#
# tidy/clazy need build/compile_commands.json, which `make build` writes — so
# both depend on `build`. Ninja's incremental rebuild makes that near-free.
LINT_SRCS := $(wildcard src/*.cpp src/*.h tests/*.cpp tests/*.h)
LINT_SRC   := $(wildcard src/*.cpp)
LINT_TESTS := $(wildcard tests/*.cpp)
LINT_CPP   := $(LINT_SRC) $(LINT_TESTS)

format:
	clang-format -i $(LINT_SRCS)

format-check:
	clang-format --dry-run --Werror $(LINT_SRCS)

theme-check:
	python3 scripts/theme-contrast.py resources/themes/*.content.json

# Both fail on any message, so that CI (the "Lint" job in Quality.yml) keeps
# the tree clean. .clang-tidy makes clang-tidy's warnings errors; clazy has no
# such switch, so its output is searched.
#
# run-clang-tidy (in the same package as clang-tidy) checks the files in
# parallel. It takes each file as a pattern to find in the compile DB.
tidy: build
	run-clang-tidy -quiet -p $(DEV_DIR) $(LINT_CPP)

# clazy ships clazy-standalone, a LibTooling driver that reads the same compile
# DB. level1 is the sane default tier (level0 = safest, level2 = noisier).
# No-ops with a hint if clazy isn't installed.
#
# The tests go without range-loop-detach. It wants a list that a call returns
# given a name before it is looped over, in case looping copies it. A list
# just returned is nobody else's, so nothing is copied, and
# "for(QAction *a : menu->actions())" is the plainest way to write a test.
clazy: build
	@if ! command -v clazy-standalone >/dev/null 2>&1; then \
	  echo "clazy-standalone not found — install clazy for Qt-specific checks"; \
	  exit 0; \
	fi; \
	out=$$(clazy-standalone -p $(DEV_DIR) -checks=level1 $(LINT_SRC) 2>&1; a=$$?; \
	  clazy-standalone -p $(DEV_DIR) -checks=level1,no-range-loop-detach $(LINT_TESTS) 2>&1; b=$$?; \
	  exit $$((a | b))); \
	status=$$?; \
	printf '%s\n' "$$out"; \
	if [ $$status -ne 0 ] || printf '%s' "$$out" | grep -q 'warning:'; then \
	  echo "clazy: messages above"; exit 1; \
	fi

lint: format-check theme-check tidy clazy

# Packaging targets (deb/rpm/dist, etc.) live in a per-OS include:
# Makefile.dist.linux, Makefile.dist.macos or Makefile.dist.windows. The leading dash means a
# missing file is silently skipped rather than breaking `make`.
-include $(DIST_INCLUDE)
