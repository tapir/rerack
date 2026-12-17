#!/bin/sh
# Regenerate the steady-state global-bus traces used by README.md.
set -eu
cd "$(dirname "$0")/../.."
BIN=build/harness/h35k_cosim
$BIN --boot-seconds 5 --program 109 --settle-seconds 3 \
  --access-trace build/harness/trace_109.txt --trace-samples 3
$BIN --boot-seconds 5 --program 108 --settle-seconds 3 \
  --access-trace build/harness/trace_108.txt --trace-samples 3
