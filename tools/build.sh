#!/bin/bash
# build.sh — build the esp32-imp firmware, show only the interesting lines.
# usage: bash tools/build.sh [extra idf.py args]
# (the IDF activate script refuses a shell whose $0 is not bash: it would exit
#  the script, so the IDF part runs under bash -c)
unset PYTHONPATH
cd "$(dirname "$0")/../firmware" || exit 1
bash -c 'unset PYTHONPATH; . "$HOME/.espressif/tools/activate_idf_v6.1.sh" >/dev/null 2>&1; idf.py build "$@"' bash "$@" > /tmp/impbuild.log 2>&1
rc=$?
grep -E "error:|FAILED|undefined reference|multiple definition" /tmp/impbuild.log | head -40
tail -4 /tmp/impbuild.log
exit $rc
