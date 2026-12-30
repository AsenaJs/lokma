//! Which runtime an executable is made from. `--target` of another system would fetch `@oven/bun-<system>` from npm, which is
//! Bun with JavaScriptCore: it can't read what Lokma writes, and it isn't what the user asked for.

use bun_options_types::compile_target::CompileTarget;

use crate::StandaloneModuleGraph::CompileError;

/// Refuses a runtime that isn't Lokma: the one of another system or version, which would have to be fetched, and a real Bun
/// in `--compile-executable-path`. Who names an address in `BUN_COMPILE_TARGET_TARBALL_URL` gets what lies there; anything
/// but `http://` and `https://` the download would pass over, and take Bun from npm. Only a file is read to see whether it
/// is a real Bun: opening a pipe would wait for its writer.
pub(crate) fn refuse_runtime_of_bun(
    target: &CompileTarget,
    executable_path: Option<&[u8]>,
) -> Result<(), CompileError> {
    let Some(path) = executable_path else {
        if target.is_this_bun()
            || bun_core::env_var::BUN_COMPILE_TARGET_TARBALL_URL
                .get()
                .is_some_and(|url| url.starts_with(b"http://") || url.starts_with(b"https://"))
        {
            return Ok(());
        }
        return Err(CompileError::fmt(format_args!(
            "Lokma {} compiles only for the system it runs on, which is '{}'. It has no runtime for '{}'.\nLeave --target out, and build on the system that the program is for.",
            bun_core::lokma_name::VERSION,
            CompileTarget::default(),
            target
        )));
    };
    let is_file = bun_sys::stat(&bun_core::ZBox::from_bytes(path))
        .is_ok_and(|stat| bun_sys::S::ISREG(stat.st_mode as _));
    if !is_file {
        return Ok(());
    }
    match bun_sys::File::read_from(bun_sys::Fd::cwd(), path) {
        Ok(image) if has_javascriptcore(&image) => Err(CompileError::fmt(format_args!(
            "'{}' is Bun, not Lokma. An executable needs the runtime of Lokma {}.",
            bstr::BStr::new(path),
            bun_core::lokma_name::VERSION
        ))),
        _ => Ok(()),
    }
}

/// Whether the names of functions of JavaScriptCore, `JSC::…`, are in `image`. Every build of Bun has thousands of them, and
/// Lokma has none.
fn has_javascriptcore(image: &[u8]) -> bool {
    let name = core::hint::black_box(HIDDEN_NAME).map(|byte| byte ^ HIDING_BIT);
    bun_core::strings::index_of(image, &name).is_some()
}

const HIDING_BIT: u8 = 0x80;

/// The text that is looked for, with another bit in each byte, so that Lokma does not find it in itself. A part of the text
/// would not do: the linker can put a constant such as `:443` right behind it.
const HIDDEN_NAME: [u8; 5] = {
    let mut name = *b"JSC::";
    let mut at = 0;
    while at < name.len() {
        name[at] ^= HIDING_BIT;
        at += 1;
    }
    name
};

#[cfg(test)]
mod tests {
    use super::has_javascriptcore;

    #[test]
    fn the_text_does_not_stand_in_lokma() {
        assert!(super::HIDDEN_NAME.iter().all(|byte| !byte.is_ascii()));
        assert!(!has_javascriptcore(b"\0JSC\0:443"));
        assert!(has_javascriptcore(b"JSC::443"));
    }

    #[test]
    fn a_real_bun_is_recognized_by_its_engine() {
        assert!(has_javascriptcore(b"\0void JSC::VM::throwException()\0"));
        assert!(has_javascriptcore(b"JSC:x JSC::"));
        assert!(!has_javascriptcore(b"\0lokma JSC: quickjs\0"));
        assert!(!has_javascriptcore(b"JSC:"));
        assert!(!has_javascriptcore(b""));
    }
}
