#!/bin/sh
set -eu
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
${CC:-cc} -Wall -Wextra -Werror -std=c11 ${CFLAGS:-} ../loader.c test.c \
    $(pkg-config --cflags --libs gtk4) -o "$tmp/test"
G_DEBUG=fatal-warnings timeout 20 "$tmp/test" "$tmp"
