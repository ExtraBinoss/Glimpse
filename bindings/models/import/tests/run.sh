#!/bin/sh
set -eu
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
python3 fixtures.py "$tmp"
${CC:-cc} -Wall -Wextra -Werror -std=c11 ${CFLAGS:-} ../scene.c test.c \
    $(pkg-config --cflags --libs gio-2.0 gdk-pixbuf-2.0) -lm -o "$tmp/test"
(cd "$tmp" && G_DEBUG=fatal-warnings timeout 20 ./test)
