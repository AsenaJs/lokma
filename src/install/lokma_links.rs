//! `bun`, `bunx` and `lokma` for the scripts of a `package.json`.
//!
//! Bun puts a link to itself into `PATH` only where no Node.js is installed, and there together with `node`
//! (`RunCommand::create_fake_temporary_node_executable`). Otherwise it relies on being installed as `bun`. Lokma is not: with
//! Node.js on the computer, a script that says `bun run x` would find no `bun`, or a real Bun. So the three names always
//! come first in the `PATH` of a script that Lokma runs.

/// Puts the folder with the links in front of `path`, with a delimiter behind it. Without the folder `path` stays as it is.
#[cfg(not(windows))]
pub fn add_to(path: &mut Vec<u8>) {
    let Some(folder) = folder() else { return };
    let mut new = Vec::with_capacity(folder.len() + 1 + path.len());
    new.extend_from_slice(folder);
    new.push(bun_paths::DELIMITER);
    new.append(path);
    *path = new;
}

#[cfg(windows)]
pub fn add_to(_path: &mut Vec<u8>) {}

/// The same for the `PATH` in `env`.
pub fn add_to_env(env: &mut bun_dotenv::Loader) {
    let mut path = env.get(b"PATH").unwrap_or_default().to_vec();
    add_to(&mut path);
    env.map.put(b"PATH", &path);
}

/// The folder, made at the first call. `None` where it cannot be made or belongs to somebody else.
#[cfg(not(windows))]
fn folder() -> Option<&'static [u8]> {
    static FOLDER: std::sync::OnceLock<Option<bun_core::ZBox>> = std::sync::OnceLock::new();
    FOLDER.get_or_init(make).as_ref().map(|it| it.as_bytes())
}

/// `/tmp` is everybody's, so the folder is used only if it is a real one, belongs to this user and nobody else may write
/// there. Two programs of the same commit share it: a link to another one is replaced, a right one is never taken away,
/// because a script may be starting it.
#[cfg(not(windows))]
fn make() -> Option<bun_core::ZBox> {
    const TMP: &str = if cfg!(target_os = "macos") {
        "/private/tmp"
    } else if cfg!(target_os = "android") {
        "/data/local/tmp"
    } else {
        "/tmp"
    };
    let own = bun_core::self_exe_path().ok()?;
    let user = bun_sys::c::getuid();
    let folder = bun_core::ZBox::from_bytes(format!(
        "{TMP}/lokma-names-{user}-{}",
        bun_core::env::GIT_SHA_SHORT
    ));
    if let Err(error) = bun_sys::mkdir(&folder, 0o700) {
        if error.get_errno() != bun_sys::E::EEXIST {
            return None;
        }
        let stat = bun_sys::lstat(&folder).ok()?;
        let mode = stat.st_mode as bun_sys::Mode;
        if bun_sys::kind_from_mode(mode) != bun_sys::FileKind::Directory
            || stat.st_uid != user
            || mode & 0o022 != 0
        {
            return None;
        }
    }
    for name in [&b"/bun"[..], b"/bunx", b"/lokma"] {
        let link = bun_core::ZBox::from_vec([folder.as_bytes(), name].concat());
        if !leads_to(&link, own.as_bytes()) {
            let _ = bun_sys::unlink(&link);
            if bun_sys::symlink(own, &link).is_err() && !leads_to(&link, own.as_bytes()) {
                return None;
            }
        }
    }
    Some(folder)
}

#[cfg(not(windows))]
fn leads_to(link: &bun_core::ZStr, target: &[u8]) -> bool {
    let mut buffer = bun_paths::path_buffer_pool::get();
    bun_sys::readlink(link, &mut buffer).is_ok_and(|length| &buffer[..length] == target)
}
