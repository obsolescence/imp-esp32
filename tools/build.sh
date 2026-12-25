#!/bin/bash
# build.sh — build the esp32-imp firmware, show only the interesting lines.
# usage: sh tools/build.sh [extra idf.py args]
unset PYTHONPATH
. "$HOME/.espressif/tools/activate_idf_v6.1.sh" >/dev/null 2>&1
cd "$(dirname "$0")/../firmware" || exit 1
idf.py build "$@" > /tmp/impbuild.log 2>&1
rc=$?
grep -E "error:|FAILED|undefined reference|multiple definition" /tmp/impbuild.log | head -40
tail -4 /tmp/impbuild.log
exit $rc
