# zeroperl test entry points.
#
# test-unit-native compares the POSIX shim with the real POSIX of $(PERL)
# and checks the stripped Unicode tables with that same Perl. In the build
# image, use the native Perl built for the target version (the Dockerfile
# does this):
#   make test-unit-native PERL=/build/native/prefix/bin/perl \
#                         PROVE=/build/native/prefix/bin/prove
#
# The wasm and integration targets read build output from ./output by
# default (see README "Build"). For a build made with
# ZEROPERL_EMBED_PREFIX=false, set PREFIX=output/perl-wasi-prefix.

.DEFAULT_GOAL := help

PERL     ?= perl
PROVE    ?= prove
NODE     ?= node
OUTPUT   ?= output
WASM     ?= $(OUTPUT)/zeroperl.wasm
EXIFTOOL ?= $(OUTPUT)/exiftool.min.pl
PREFIX   ?=
PREFIX_DIR ?= $(OUTPUT)/perl-wasi-prefix
GEN      ?= gen
REPORT   ?= $(GEN)/zeroperl-changes-feedback.md
SIZE_JSON ?= $(GEN)/prefix-size-report.json

PREFIX_ARG = $(if $(PREFIX),--prefix $(PREFIX))

.PHONY: help test test-unit-native test-unit-node test-unit-wasm test-integration size-report

help:
	@printf '%s\n' \
	  'Available targets' \
	  '  make help             Show this menu' \
	  '  make test             Run all four test suites' \
	  '  make test-unit-native Run the build tool unit tests with Perl' \
	  '  make test-unit-node   Run the Node tool unit tests' \
	  '  make test-unit-wasm   Run the Perl unit tests inside zeroperl.wasm' \
	  '  make test-integration Run the ExifTool integration tests' \
	  '  make size-report      Report the size of the Perl prefix'

test: test-unit-native test-unit-node test-unit-wasm test-integration

test-unit-native:
	$(PROVE) --exec '$(PERL)' tests/unit

tools/node_modules:
	npm --prefix tools ci

test-unit-node: tools/node_modules
	$(NODE) --test tests/node/*.test.mjs

test-unit-wasm: tools/node_modules
	$(NODE) tools/wasm-unit.mjs $(WASM) $(PREFIX_ARG)

size-report: tools/node_modules
	$(NODE) tools/prefix-size-report.mjs $(PREFIX_DIR) --wasm $(WASM) \
		--json $(SIZE_JSON) --text $(GEN)/prefix-size-report.txt

test-integration: tools/node_modules
	@if [ -d "$(PREFIX_DIR)" ]; then \
		$(MAKE) --no-print-directory size-report; \
	fi
	$(NODE) tools/exiftool-integration.mjs --wasm $(WASM) --exiftool $(EXIFTOOL) \
		$(PREFIX_ARG) --report $(REPORT) \
		$$([ -f "$(SIZE_JSON)" ] && echo --size-json "$(SIZE_JSON)")
