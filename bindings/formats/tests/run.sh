#!/bin/sh
set -eu
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
${CC:-clang} -Wall -Wextra -Werror -std=c23 ${CFLAGS:-} ../formats.c test.c \
    $(pkg-config --cflags --libs gtk4 json-glib-1.0 freetype2) -ldl -lm -o "$tmp/test"
mkdir "$tmp/engines"
${CC:-clang} -Wall -Wextra -Werror -std=c23 ${CFLAGS:-} -shared -fPIC ../formats.c \
    $(pkg-config --cflags --libs gtk4 json-glib-1.0 freetype2) -ldl -lm -o "$tmp/engines/formats.so"
${CC:-clang} -Wall -Wextra -Werror -std=c23 ${CFLAGS:-} ../../gtk/loader/loader.c pages.c \
    $(pkg-config --cflags --libs gtk4) -ldl -o "$tmp/pages"
fixtures=$PWD/pdf.py
cd "$tmp"
python3 "$fixtures"
printf 'Hello\n' > hello.txt
zip -q sample.zip hello.txt
tar -cf sample.tar hello.txt
python3 - <<'PYTHON'
import tarfile
for name, entries in [('empty', []), ('many', [str(i) for i in range(513)]), ('long', ['x'*513])]:
    with tarfile.open(name + '.tar', 'w') as archive:
        for entry in entries:
            archive.addfile(tarfile.TarInfo(entry))
PYTHON
gzip -c sample.tar > sample.tgz
truncate -s 33M big
tar -czf large.tgz big
cp "$(fc-match -f '%{file}' sans)" sample.ttf
G_DEBUG=fatal-warnings timeout 30 ./test
G_DEBUG=fatal-warnings timeout 30 ./pages
