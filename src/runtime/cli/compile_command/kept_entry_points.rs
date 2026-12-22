use bun_bundler::aot::FileIdentity;
use bun_core::ZBox;
use bun_paths::Path;

use super::CompileFailure;

/// Letter case and `./` spell one place in several ways, so the files themselves are compared. The executable replaces what
/// is at `outfile`: a link to an entry point is another place, unless it is the entry point as it was `written`.
pub(crate) fn check_entry_points_are_kept<'a>(
    outfile: &[u8],
    mut written: impl Iterator<Item = &'a [u8]>,
    mut sources: impl Iterator<Item = &'a [u8]>,
) -> Result<(), CompileFailure> {
    let path = ZBox::from_bytes(outfile);
    let (Ok(place), Ok(target)) = (bun_sys::lstat(&path), bun_sys::stat(&path)) else {
        return Ok(());
    };
    let target_identity = identify(&target, || real_path(outfile));
    let source = sources.find(|path| {
        bun_sys::stat(&ZBox::from_bytes(path))
            .is_ok_and(|found| identify(&found, || real_path(path)).is_same_file(&target_identity))
    });
    let Some(source) = source else {
        return Ok(());
    };
    let is_overwritten = match bun_sys::S::ISLNK(place.st_mode as _) {
        // Of a file with several hard links, one is replaced and the others stay.
        false => target.st_nlink == 1 || real_path(outfile) == real_path(source),
        true => {
            let link = identify(&place, || real_path_of_link(outfile));
            written.any(|path| {
                bun_sys::lstat(&ZBox::from_bytes(path)).is_ok_and(|found| {
                    identify(&found, || real_path_of_link(path)).is_same_file(&link)
                })
            })
        }
    };
    match is_overwritten {
        true => Err(CompileFailure::OverwritesEntryPoint {
            outfile: outfile.to_vec(),
        }),
        false => Ok(()),
    }
}

fn identify(stat: &bun_sys::Stat, find_path: impl FnOnce() -> Option<Vec<u8>>) -> FileIdentity {
    FileIdentity::new(stat.st_dev as u64, stat.st_ino as u64, find_path)
}

/// The path of the link itself.
fn real_path_of_link(path: &[u8]) -> Option<Vec<u8>> {
    let folder = bun_paths::dirname(path).filter(|folder| !folder.is_empty());
    let folder = real_path(folder.unwrap_or(b"."))?;
    Some(Path::from_parts(&[&folder, bun_paths::basename(path)]).to_vec())
}

pub(super) fn real_path(path: &[u8]) -> Option<Vec<u8>> {
    let mut buffer = bun_paths::path_buffer_pool::get();
    let found = bun_sys::realpath(&ZBox::from_bytes(path), &mut buffer).ok()?;
    Some(found.to_vec())
}
