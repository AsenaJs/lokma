# What a stranger gets

`stranger.sh <lokma> [<real bun>]` checks on a finished program that nothing speaks or acts for Bun: versions, `upgrade`, `--target`, help texts, crash reports, and the `bun` of a `package.json`. With a real Bun as the second file it also checks that Bun is refused as a runtime. Nothing is fetched: the registry is an address where nobody answers. It works in a temporary folder, takes a few seconds, and ends with a code other than 0 when something is wrong.

`RUN` is put in front of every start of the program, for example `RUN="limited run"`.

`stranger.sh --words` tests the replacement of names (`src/bun_core/lokma_words.rs`) with `rustc` alone.
