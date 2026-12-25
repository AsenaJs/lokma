#!/usr/bin/env bash
set -uo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/lokma-stranger.XXXXXX")
trap 'rm -rf "$work"' EXIT

if [ "${1:-}" = --words ]; then
  rustc --edition 2024 --test -A dead_code -o "$work/words" "$root/src/bun_core/lokma_words.rs" && "$work/words"
  exit
fi

lokma=$(realpath "${1:?usage: stranger.sh <lokma> [<real bun>] | --words}")
bun=${2:+$(realpath "$2")}
version=$(tr -d '"\n' < "$root/src/lokma/version.json")
ln -s "$lokma" "$work/lokma"
ln -s "$lokma" "$work/bun"
mkdir "$work/bin" "$work/project" "$work/empty" "$work/tmp"
cd "$work/project" || exit 1
export BUN_TMPDIR="$work/tmp" BUN_INSTALL="$work/tmp/install" NO_COLOR=1 npm_config_ignore_scripts=false npm_config_registry=http://127.0.0.1:9/ BUN_CONFIG_REGISTRY=http://127.0.0.1:9/
unset BUN_CRASH_REPORT_URL
failed=0

start() { ${RUN:-} "$@"; }

check() {
  local name=$1 code=$2 pattern=$3
  shift 3
  local text status
  text=$(start "$@" 2>&1 < /dev/null)
  status=$?
  if [ "$code" = any ] || [ "$status" = "$code" ]; then
    if printf '%s\n' "$text" | grep -Eq -- "$pattern"; then
      echo "ok    $name"
      return
    fi
  fi
  failed=1
  echo "FAIL  $name: code $status, expected $code and /$pattern/"
  printf '%s\n' "$text" | head -8 | sed 's/^/      /'
}

never() {
  local name=$1 pattern=$2 needed=$3
  shift 3
  local text
  text=$(start "$@" 2>&1 < /dev/null)
  if ! printf '%s\n' "$text" | grep -Eq -- "$needed"; then
    failed=1
    echo "FAIL  $name: /$needed/ is missing in the answer"
    printf '%s\n' "$text" | head -8 | sed 's/^/      /'
  elif printf '%s\n' "$text" | grep -Eq -- "$pattern"; then
    failed=1
    echo "FAIL  $name: /$pattern/ is in the answer"
  else
    echo "ok    $name"
  fi
}

lacks() {
  local name=$1 pattern=$2 needed=$3
  shift 3
  local text status
  text=$(start "$@" 2>&1 < /dev/null)
  status=$?
  if [ "$status" = 0 ] && printf '%s\n' "$text" | grep -Eq -- "$needed" && ! printf '%s\n' "$text" | grep -Eq -- "$pattern"; then
    echo "ok    $name"
  else
    failed=1
    echo "FAIL  $name: code $status, /$needed/ is missing, or /$pattern/ is in it"
    printf '%s\n' "$text" | grep -E -- "$pattern" | head -8 | sed 's/^/      /'
  fi
}

number=${version//./\\.}
check "--version" 0 "^$number\$" "$work/lokma" --version
check "--revision" 0 "^$number(\\+[0-9a-f]+)?\$" "$work/lokma" --revision
check "the version of Bun under the name bun" 0 '^1\.[0-9]+\.[0-9]+' "$work/bun" --version
check "process.versions" 0 "^$number 1\\." "$work/lokma" -p 'process.versions.lokma + " " + process.versions.bun'

check "upgrade says how" 1 'npm install -g @asenajs/lokma@latest' "$work/lokma" upgrade
never "upgrade names our package alone" '(npm|pnpm|yarn|bun) +(install|add|i) +(-g +)?lokma([@ ]|$)' 'npm install -g @asenajs/lokma@latest' "$work/lokma" upgrade
never "upgrade --help names our package alone" '(npm|pnpm|yarn|bun) +(install|add|i) +(-g +)?lokma([@ ]|$)' 'npm install -g @asenajs/lokma@latest' "$work/lokma" upgrade --help
check "upgrade with a package names update" 1 'Use `lokma update react` instead' "$work/lokma" upgrade react
check "upgrade with a package speaks of Lokma" 1 'updates Lokma itself, and does not take package names' "$work/lokma" upgrade react
check "upgrade keeps the name of a package" 1 'Use `lokma update --dev bun` instead' "$work/lokma" upgrade --dev bun
check "upgrade with an empty argument" 1 'Use `lokma update ` instead' "$work/lokma" upgrade ""
check "upgrade with a file" 1 'Use `lokma update ./hello.ts` instead' "$work/lokma" upgrade ./hello.ts
check "upgrade --canary says how" 1 'npm install -g @asenajs/lokma@latest' env HTTPS_PROXY=http://127.0.0.1:9 "$work/lokma" upgrade --canary
check "upgrade with BUN_OPTIONS" 1 'npm install -g @asenajs/lokma@latest' env BUN_OPTIONS=--no-install HTTPS_PROXY=http://127.0.0.1:9 "$work/lokma" upgrade
check "a flag in front of upgrade" 1 'npm install -g @asenajs/lokma@latest' env HTTPS_PROXY=http://127.0.0.1:9 "$work/lokma" --smol upgrade
check "a flag in front of upgrade with a package" 1 'Use `lokma update react` instead' env HTTPS_PROXY=http://127.0.0.1:9 "$work/lokma" --smol upgrade react
check "upgrade --stable says how" 1 'npm install -g @asenajs/lokma@latest' "$work/lokma" upgrade --stable
check "discord" 1 'AsenaJs/lokma/issues' "$work/lokma" discord
check "completions" 1 'no completions' "$work/lokma" completions

echo 'console.log("hello")' > hello.ts
case $(uname -s) in Darwin) other=bun-linux-x64 ;; *) other=bun-darwin-arm64 ;; esac
case $(uname -s) in Darwin) own=bun-darwin ;; *) own=bun-linux ;; esac
case $(uname -m) in x86_64) own=$own-x64 ;; *) own=$own-arm64 ;; esac
check "--target of another system" 1 'compiles only for the system it runs on' "$work/lokma" build --compile "--target=$other" hello.ts --outfile other
check "--target of another version" 1 'compiles only for the system it runs on' "$work/lokma" build --compile "--target=$own-v1.2.0" hello.ts --outfile other
check "--target of the own system" 0 '.' "$work/lokma" build --compile "--target=$own" hello.ts --outfile own
check "the program for the own system" 0 '^hello$' ./own
check "a program with the command line" 0 '.' "$work/lokma" build --compile --no-trim hello.ts --outfile whole
bun_version=$(start "$work/lokma" -p Bun.version 2> /dev/null)
check "its --version with BUN_BE_BUN=1" 0 "^${bun_version//./\\.}\$" env BUN_BE_BUN=1 ./whole --version
check "its --revision with BUN_BE_BUN=1" 0 "^${bun_version//./\\.}([-+]|\$)" env BUN_BE_BUN=1 ./whole --revision
check "its upgrade with BUN_BE_BUN=1 fetches nothing" 1 'does not update itself' env BUN_BE_BUN=1 HTTPS_PROXY=http://127.0.0.1:9 ./whole upgrade
check "its upgrade --help with BUN_BE_BUN=1" 0 'does not update itself' env BUN_BE_BUN=1 ./whole upgrade --help
check "upgrade --help under the name bun" 0 'does not update itself' "$work/bun" upgrade --help
check "its upgrade of a package with BUN_BE_BUN=1 names update" 1 'Use `bun update bun-types --dev` instead' env BUN_BE_BUN=1 ./whole upgrade bun-types --dev
check "upgrade of a package under the name bun names update" 1 'Use `bun update bun-types --dev` instead' "$work/bun" upgrade bun-types --dev
check "it speaks of Bun there" 1 'updates Bun itself, and does not take package names' "$work/bun" upgrade bun-types
check "upgrade under the name bun fetches nothing" 1 'does not update itself' env HTTPS_PROXY=http://127.0.0.1:9 "$work/bun" upgrade
BUN_COMPILE_TARGET_TARBALL_URL=./bun.tgz check "an address that is none" 1 'compiles only for the system it runs on' "$work/lokma" build --compile "--target=$other" hello.ts --outfile other
check "Bun.build with a target" 0 'compiles only for the system it runs on' "$work/lokma" -e "const r = await Bun.build({ entrypoints: ['./hello.ts'], compile: { target: '$other', outfile: 'other' }, throw: false }).catch(e => ({ logs: [e, ...(e.errors ?? [])] })); console.log(r.logs.map(String).join('\n'))"
if [ -n "$bun" ]; then
  check "a real Bun as the runtime" 1 'is Bun, not Lokma' "$work/lokma" build --compile "--compile-executable-path=$bun" hello.ts --outfile other
fi

for command in "" run test build install add x init create upgrade pm; do
  lacks "help of '$command'" '(^|[ `(])(bun|bunx) |oven-sh|bun\.com/discord' 'lokma' "$work/lokma" $command --help
done

printf '#!/bin/sh\necho a real node\n' > "$work/bin/node"
printf '#!/bin/sh\necho another bun\n' > "$work/bin/bun"
chmod +x "$work/bin/node" "$work/bin/bun"
mkdir -p node_modules/.bin
cp "$work/bin/bun" node_modules/.bin/bun
cat > package.json <<'J'
{ "name": "stranger", "scripts": {
  "say": "bun -p 'typeof process.versions.lokma'",
  "outer": "bun run say",
  "npm": "npm run say",
  "named": "lokma -p 'typeof process.versions.lokma'",
  "links": "command -v bunx",
  "asks": "bun --version",
  "postinstall": "bun -p '\"in postinstall \" + typeof process.versions.lokma'"
} }
J
for script in say outer npm named; do
  PATH="$work/bin:$PATH" check "script '$script' runs with Lokma" 0 '^string$' "$work/lokma" run "$script"
done
PATH="$work/bin:$PATH" check "bunx in a script" 0 '/lokma-names-[0-9]+-[^/]*/bunx$' "$work/lokma" run links
PATH="$work/bin:$PATH" check "bun --version in a script" 0 '^1\.' "$work/lokma" run asks
PATH="$work/bin:$PATH" check "postinstall runs with Lokma" 0 'in postinstall string' "$work/lokma" install

printf '#!/bin/sh\necho "$@" >> "%s/calls"\n' "$work" > "$work/bin/curl"
chmod +x "$work/bin/curl"
crash='require("bun:internal-for-testing").crash_handler.segfault()'
export BUN_GARBAGE_COLLECTOR_LEVEL=0 BUN_FEATURE_FLAG_INTERNAL_FOR_TESTING=1
for setting in 0 1; do
  PATH="$work/bin:$PATH" check "crash with BUN_ENABLE_CRASH_REPORTING=$setting" any 'AsenaJs/lokma/issues' env "BUN_ENABLE_CRASH_REPORTING=$setting" "$work/lokma" -e "$crash"
done
sleep 1
if [ -e "$work/calls" ]; then
  failed=1
  echo "FAIL  a crash was reported: $(head -c 200 "$work/calls")"
else
  echo "ok    no crash was reported"
fi

cd "$work/empty" || exit 1
check "init" any '.' "$work/lokma" init --yes
if ! grep -q lokma README.md || grep -Eq '`bun |^bun ' README.md; then
  failed=1
  echo "FAIL  README.md of init is missing, or speaks of bun"
else
  echo "ok    README.md of init"
fi
exit $failed
