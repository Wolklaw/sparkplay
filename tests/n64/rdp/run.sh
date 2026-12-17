#!/bin/sh
cd "$(dirname "$0")" && gcc -std=gnu11 -O2 -I../../../core -Wall -Wextra -Wno-unused-parameter rdp_test.c ../../../core/n64/rdp.c -o /tmp/rdp_test && /tmp/rdp_test
