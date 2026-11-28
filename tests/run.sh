#!/bin/sh
# run.sh - compile et lance les tests purs (sans Windows) avec gcc, sanitizers actifs.
# La liste des tests et de leurs sources est dans tests/pure.list (partagee avec build.cmd).
set -e
cd "$(dirname "$0")/.."
mkdir -p tests/bin
CFLAGS="-std=c11 -Wall -Wextra -Werror -I. -D_POSIX_C_SOURCE=200809L -fsanitize=address,undefined -fno-sanitize-recover=undefined"
while read -r nom sources; do
    [ -z "$nom" ] && continue
    gcc $CFLAGS "tests/$nom.c" $sources -o "tests/bin/$nom" -lm
    "./tests/bin/$nom"
done < tests/pure.list
