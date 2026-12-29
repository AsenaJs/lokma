# The tests of the specification of WebAssembly

`core.tar.zst` and `simd.tar.zst` hold the 90 files of `test/core` and the 58 files of `test/core/simd` of [WebAssembly/spec](https://github.com/WebAssembly/spec), tag `wg-2.0`, commit `fffc6e12fa454e475455a7b58d3b5dc343980c10`, unchanged. Their licence is the Apache License 2.0, `LICENSE` beside them.

`../wasm_spec.c` runs them with `../wasm/wast.js`. The claims that do not hold are named there with their reason, and one more or one less turns the unit red.
