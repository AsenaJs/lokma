#!/bin/bash
here=$(dirname "$(realpath "$0")"); cd "$1" || exit 1
export ASAN_OPTIONS=detect_stack_use_after_return=0:symbolize=0:detect_leaks=0 LIMIT_SECONDS=60
bad=0
for t in deadlines stops threads; do python3 $here/link.py core $here/$t.c $t || exit 1; done
go() { limited run ./"$@" 2>&1 | tail -2; [ ${PIPESTATUS[0]} = 0 ] || bad=1; }
for tier in "" 0; do [ -n "$tier" ] && export BASELINE=$tier; go stops; go deadlines ${COUNT:-1000} ${SEED:-31}; done
unset BASELINE; go threads; echo "bad: $bad"; exit $bad
