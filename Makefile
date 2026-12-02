# zeroperl test entry points.
#
#   make test-unit-native   unit tests for the build tools (Perl, prove)
#   make test-unit-node     unit tests for the Node test tools (node --test)
#   make test-unit-wasm     Perl tests that run inside zeroperl.wasm (Node)
#   make test-integration   ExifTool date-handling integration test (Node)
#   make size-report        size of each part of the Perl prefix (Node)
#   make test               all four test targets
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

.PHONY: test test-unit-native test-unit-node test-unit-wasm test-integration size-report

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
