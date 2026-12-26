# What a stranger gets

`stranger.sh <lokma> [<real bun>]` checks on a finished program that nothing speaks or acts for Bun: versions, `upgrade`, `--target`, help texts, crash reports, and the `bun` of a `package.json`. With a real Bun as the second file it also checks that Bun is refused as a runtime. Nothing is fetched: the registry is an address where nobody answers. It works in a temporary folder, takes a few seconds, and ends with a code other than 0 when something is wrong.

`RUN` is put in front of every start of the program, for example `RUN="limited run"`.

`stranger.sh --words` tests the replacement of names (`src/bun_core/lokma_words.rs`) with `rustc` alone.

# Whether the languages leave

`languages.sh <lokma>` builds programs that no build can prove (`Function`, `import()` of a computed name, `Bun.build` with `--trim`) and a plain one. Each asks for no language, so each has to be at least 5 MB smaller than the same program with `--keep=locale:de`, and `--trim-locales=de` has to lie between the two. One reference from a function that stays holds the data of all languages, and nothing but the size tells. `test/bundler/compile-languages.test.ts` asks the same in the test suite, this takes ten seconds on a finished program. `RUN` as above.
