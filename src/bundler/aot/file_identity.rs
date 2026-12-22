use bun_paths::Path;
use bun_sys::{Fd, File, O};

/// Two spellings of one file have the same identity.
#[derive(PartialEq, Eq, Hash)]
pub struct FileIdentity {
    device: u64,
    inode: u64,
    /// Of a file without an inode number.
    path: Option<Vec<u8>>,
}

/// Some file systems report 0 for every file, and on Windows also `u64::MAX`.
fn is_valid_inode(inode: u64) -> bool {
    !matches!(inode, 0 | u64::MAX)
}

impl FileIdentity {
    pub fn new(
        device: u64,
        inode: u64,
        find_path: impl FnOnce() -> Option<Vec<u8>>,
    ) -> FileIdentity {
        FileIdentity {
            device,
            inode,
            path: if is_valid_inode(inode) {
                None
            } else {
                find_path()
            },
        }
    }

    /// Follows symlinks. Fails for a regular file that has neither an inode number nor a path.
    pub(crate) fn at(dir: Fd, path: &[u8]) -> bun_sys::Result<FileIdentity> {
        let stat = bun_sys::fstatat(dir, &Path::from(path))?;
        let (device, inode) = (stat.st_dev as u64, stat.st_ino as u64);
        if is_valid_inode(inode) || !bun_sys::S::ISREG(stat.st_mode as bun_sys::Mode) {
            return Ok(FileIdentity::new(device, inode, || None));
        }
        let file = File::openat(dir, path, O::RDONLY | O::CLOEXEC, 0)?;
        let mut buf = bun_paths::path_buffer_pool::get();
        let real_path = bun_sys::get_fd_path(file.fd(), &mut buf)?;
        Ok(FileIdentity::new(device, inode, || {
            Some(real_path.to_vec())
        }))
    }

    pub fn is_same_file(&self, other: &FileIdentity) -> bool {
        self.device == other.device
            && self.inode == other.inode
            && (is_valid_inode(self.inode) || (self.path.is_some() && self.path == other.path))
    }
}
