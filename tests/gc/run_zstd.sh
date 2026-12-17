#!/bin/sh
# Builds the zstd test and cross-checks the decoder against Python's compression.zstd
# (Python 3.14+). Usage: tests/gc/run_zstd.sh
set -e
cd "$(dirname "$0")/../.."
mkdir -p build
${CC:-cc} -std=gnu11 -O2 -Wall -Wextra -Icore -o build/zstd_test tests/gc/zstd_test.c core/gc/zstd.c
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
python3 -I tests/gc/zstd_check.py build/zstd_test "$work"
