//! `bun`, `bunx` and `lokma` for the scripts of a `package.json`.
//!
//! Bun puts a link to itself into `PATH` only where no Node.js is installed, and there together with `node`
//! (`RunCommand::create_fake_temporary_node_executable`). Otherwise it relies on being installed as `bun`. Lokma is not: with
//! Node.js on the computer, a script that says `bun run x` would find no `bun`, or a real Bun. So the three names always
//! come first in the `PATH` of a script that Lokma runs.

/// Puts the folder with the links in front of `path`. Without the folder `path` stays as it is. An empty `path` gets no
/// delimiter, because an empty entry is the current folder.
#[cfg(not(windows))]
pub fn add_to(path: &mut Vec<u8>) {
    let Some(folder) = folder() else { return };
    let mut new = Vec::with_capacity(folder.len() + 1 + path.len());
    new.extend_from_slice(folder);
    if !path.is_empty() {
        new.push(bun_paths::DELIMITER);
        new.append(path);
    }
    *path = new;
}

/// Lokma 0.1.0 is not built for Windows, where a link needs another kind of file.
#[cfg(windows)]
pub fn add_to(_path: &mut Vec<u8>) {}

/// The same for the `PATH` in `env`, once it is complete: `node_modules/.bin` of a project may hold a `bun` too.
pub fn add_to_env(env: &mut bun_dotenv::Map) {
    let mut path = env.get(b"PATH").unwrap_or_default().to_vec();
    add_to(&mut path);
    env.put(b"PATH", &path);
}

/// The folder, made at the first call. `None` where it cannot be made or belongs to somebody else, and then one line says
/// that scripts may find another program.
#[cfg(not(windows))]
fn folder() -> Option<&'static [u8]> {
    static FOLDER: std::sync::OnceLock<Option<bun_core::ZBox>> = std::sync::OnceLock::new();
    let folder = FOLDER.get_or_init(|| {
        let own = bun_core::self_exe_path().ok()?;
        let folder = path_of_folder(own.as_bytes());
        if make(&folder, own) {
            return Some(folder);
        }
        bun_core::warn!(
            "{} cannot be made or belongs to somebody else. Scripts may start another program than Lokma, or none",
            bstr::BStr::new(folder.as_bytes()),
        );
        None
    });
    folder.as_ref().map(|it| it.as_bytes())
}

/// Every copy of Lokma has a folder of its own, so that a link never changes while a script of another copy uses it.
#[cfg(not(windows))]
fn path_of_folder(own: &[u8]) -> bun_core::ZBox {
    const TMP: &str = if cfg!(target_os = "macos") {
        "/private/tmp"
    } else if cfg!(target_os = "android") {
        "/data/local/tmp"
    } else {
        "/tmp"
    };
    let user = bun_sys::c::geteuid();
    let copy = bun_wyhash::hash(own);
    bun_core::ZBox::from_bytes(format!("{TMP}/lokma-names-{user}-{copy:x}"))
}

/// `/tmp` is everybody's, so the folder is used only if it is a real one, belongs to this user and nobody else may write
/// there. A link that is there is never taken away, because a script may be starting it: one that leads elsewhere makes the
/// folder useless.
#[cfg(not(windows))]
fn make(folder: &bun_core::ZStr, own: &bun_core::ZStr) -> bool {
    if let Err(error) = bun_sys::mkdir(folder, 0o700) {
        if error.get_errno() != bun_sys::E::EEXIST {
            return false;
        }
        let Ok(stat) = bun_sys::lstat(folder) else {
            return false;
        };
        let mode = stat.st_mode as bun_sys::Mode;
        if bun_sys::kind_from_mode(mode) != bun_sys::FileKind::Directory
            || stat.st_uid != bun_sys::c::geteuid()
            || mode & 0o022 != 0
        {
            return false;
        }
    }
    [&b"/bun"[..], b"/bunx", b"/lokma"].iter().all(|name| {
        let link = bun_core::ZBox::from_vec([folder.as_bytes(), name].concat());
        leads_to(&link, own.as_bytes())
            || bun_sys::symlink(own, &link).is_ok()
            || leads_to(&link, own.as_bytes())
    })
}

#[cfg(not(windows))]
fn leads_to(link: &bun_core::ZStr, target: &[u8]) -> bool {
    let mut buffer = bun_paths::path_buffer_pool::get();
    bun_sys::readlink(link, &mut buffer).is_ok_and(|length| &buffer[..length] == target)
}
