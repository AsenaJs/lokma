#![forbid(unsafe_code)]

#[cfg(not(bun_engine_quickjs))]
use bun_aot as _;
use bun_runtime as _;
