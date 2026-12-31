#!/bin/bash
here=$(dirname "$(realpath "$0")"); export LOKMA=${LOKMA:-$(realpath "$here/../../../../..")}; . "$LOKMA/tools/env.sh" > /dev/null
file=$1; shift; LIMIT_SECONDS=${LIMIT_SECONDS:-3000} exec limited run bun "$here/$file.ts" "$@"
