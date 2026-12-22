//! The names and values of `require("node:constants")`, in the order Node lists them, and what
//! `process.binding("constants")` has beside them.
//!
//! What the C library defines comes from `libc`. BoringSSL is the same everywhere: its values are
//! those of `vendor/boringssl/include/openssl`. Where the Windows CRT lacks a name, the value is
//! libuv's (`uv/win.h`).

#[derive(Clone, Copy)]
pub(crate) enum Constant {
    Number(f64),
    Text(&'static str),
}

/// Where `process.binding("constants")` has a constant of `node:constants`.
#[derive(Clone, Copy, PartialEq, Eq)]
pub(crate) enum Group {
    Dlopen,
    Errno,
    Priority,
    Signals,
    Fs,
    OpenSsl,
    Tls,
    /// Options that OpenSSL has only for programs that still name them.
    OldOpenSsl,
}

const DEFAULT_CIPHER_LIST: &str = concat!(
    "TLS_AES_256_GCM_SHA384:",
    "TLS_CHACHA20_POLY1305_SHA256:",
    "TLS_AES_128_GCM_SHA256:",
    "ECDHE-RSA-AES128-GCM-SHA256:",
    "ECDHE-ECDSA-AES128-GCM-SHA256:",
    "ECDHE-RSA-AES256-GCM-SHA384:",
    "ECDHE-ECDSA-AES256-GCM-SHA384:",
    "DHE-RSA-AES128-GCM-SHA256:",
    "ECDHE-RSA-AES128-SHA256:",
    "DHE-RSA-AES128-SHA256:",
    "ECDHE-RSA-AES256-SHA384:",
    "DHE-RSA-AES256-SHA384:",
    "ECDHE-RSA-AES256-SHA256:",
    "DHE-RSA-AES256-SHA256:",
    "HIGH:",
    "!aNULL:",
    "!eNULL:",
    "!EXPORT:",
    "!DES:",
    "!RC4:",
    "!MD5:",
    "!PSK:",
    "!SRP:",
    "!CAMELLIA"
);

/// Gives `put` every constant of this platform.
pub(crate) fn for_each(put: &mut dyn FnMut(Group, &'static str, Constant)) {
    let mut group = Group::Dlopen;
    macro_rules! number {
        ($name:ident, $value:expr) => {
            put(group, stringify!($name), Constant::Number($value as f64))
        };
    }
    macro_rules! from_libc {
        ($name:ident) => {
            number!($name, libc::$name)
        };
    }
    #[cfg(windows)]
    macro_rules! winsock {
        ($name:ident) => {
            number!($name, bun_sys::windows::Win32Error::$name.0)
        };
    }
    macro_rules! text {
        ($name:ident, $value:expr) => {
            put(group, stringify!($name), Constant::Text($value))
        };
    }

    #[cfg(unix)]
    from_libc!(RTLD_LAZY);
    #[cfg(unix)]
    from_libc!(RTLD_NOW);
    #[cfg(unix)]
    from_libc!(RTLD_GLOBAL);
    #[cfg(unix)]
    from_libc!(RTLD_LOCAL);
    #[cfg(all(target_os = "linux", target_env = "gnu"))]
    from_libc!(RTLD_DEEPBIND);
    group = Group::Errno;
    from_libc!(E2BIG);
    from_libc!(EACCES);
    from_libc!(EADDRINUSE);
    from_libc!(EADDRNOTAVAIL);
    from_libc!(EAFNOSUPPORT);
    from_libc!(EAGAIN);
    from_libc!(EALREADY);
    from_libc!(EBADF);
    from_libc!(EBADMSG);
    from_libc!(EBUSY);
    from_libc!(ECANCELED);
    from_libc!(ECHILD);
    from_libc!(ECONNABORTED);
    from_libc!(ECONNREFUSED);
    from_libc!(ECONNRESET);
    from_libc!(EDEADLK);
    from_libc!(EDESTADDRREQ);
    from_libc!(EDOM);
    #[cfg(unix)]
    from_libc!(EDQUOT);
    from_libc!(EEXIST);
    from_libc!(EFAULT);
    from_libc!(EFBIG);
    from_libc!(EHOSTUNREACH);
    from_libc!(EIDRM);
    from_libc!(EILSEQ);
    from_libc!(EINPROGRESS);
    from_libc!(EINTR);
    from_libc!(EINVAL);
    from_libc!(EIO);
    from_libc!(EISCONN);
    from_libc!(EISDIR);
    from_libc!(ELOOP);
    from_libc!(EMFILE);
    from_libc!(EMLINK);
    from_libc!(EMSGSIZE);
    #[cfg(unix)]
    from_libc!(EMULTIHOP);
    from_libc!(ENAMETOOLONG);
    from_libc!(ENETDOWN);
    from_libc!(ENETRESET);
    from_libc!(ENETUNREACH);
    from_libc!(ENFILE);
    from_libc!(ENOBUFS);
    #[cfg(not(target_os = "freebsd"))]
    from_libc!(ENODATA);
    from_libc!(ENODEV);
    from_libc!(ENOENT);
    from_libc!(ENOEXEC);
    from_libc!(ENOLCK);
    from_libc!(ENOLINK);
    from_libc!(ENOMEM);
    from_libc!(ENOMSG);
    from_libc!(ENOPROTOOPT);
    from_libc!(ENOSPC);
    #[cfg(not(target_os = "freebsd"))]
    from_libc!(ENOSR);
    #[cfg(not(target_os = "freebsd"))]
    from_libc!(ENOSTR);
    from_libc!(ENOSYS);
    from_libc!(ENOTCONN);
    from_libc!(ENOTDIR);
    from_libc!(ENOTEMPTY);
    from_libc!(ENOTSOCK);
    from_libc!(ENOTSUP);
    from_libc!(ENOTTY);
    from_libc!(ENXIO);
    from_libc!(EOPNOTSUPP);
    from_libc!(EOVERFLOW);
    from_libc!(EPERM);
    from_libc!(EPIPE);
    from_libc!(EPROTO);
    from_libc!(EPROTONOSUPPORT);
    from_libc!(EPROTOTYPE);
    from_libc!(ERANGE);
    from_libc!(EROFS);
    from_libc!(ESPIPE);
    from_libc!(ESRCH);
    #[cfg(unix)]
    from_libc!(ESTALE);
    #[cfg(not(target_os = "freebsd"))]
    from_libc!(ETIME);
    from_libc!(ETIMEDOUT);
    from_libc!(ETXTBSY);
    from_libc!(EWOULDBLOCK);
    from_libc!(EXDEV);
    #[cfg(windows)]
    winsock!(WSAEINTR);
    #[cfg(windows)]
    winsock!(WSAEBADF);
    #[cfg(windows)]
    winsock!(WSAEACCES);
    #[cfg(windows)]
    winsock!(WSAEFAULT);
    #[cfg(windows)]
    winsock!(WSAEINVAL);
    #[cfg(windows)]
    winsock!(WSAEMFILE);
    #[cfg(windows)]
    winsock!(WSAEWOULDBLOCK);
    #[cfg(windows)]
    winsock!(WSAEINPROGRESS);
    #[cfg(windows)]
    winsock!(WSAEALREADY);
    #[cfg(windows)]
    winsock!(WSAENOTSOCK);
    #[cfg(windows)]
    winsock!(WSAEDESTADDRREQ);
    #[cfg(windows)]
    winsock!(WSAEMSGSIZE);
    #[cfg(windows)]
    winsock!(WSAEPROTOTYPE);
    #[cfg(windows)]
    winsock!(WSAENOPROTOOPT);
    #[cfg(windows)]
    winsock!(WSAEPROTONOSUPPORT);
    #[cfg(windows)]
    winsock!(WSAESOCKTNOSUPPORT);
    #[cfg(windows)]
    winsock!(WSAEOPNOTSUPP);
    #[cfg(windows)]
    winsock!(WSAEPFNOSUPPORT);
    #[cfg(windows)]
    winsock!(WSAEAFNOSUPPORT);
    #[cfg(windows)]
    winsock!(WSAEADDRINUSE);
    #[cfg(windows)]
    winsock!(WSAEADDRNOTAVAIL);
    #[cfg(windows)]
    winsock!(WSAENETDOWN);
    #[cfg(windows)]
    winsock!(WSAENETUNREACH);
    #[cfg(windows)]
    winsock!(WSAENETRESET);
    #[cfg(windows)]
    winsock!(WSAECONNABORTED);
    #[cfg(windows)]
    winsock!(WSAECONNRESET);
    #[cfg(windows)]
    winsock!(WSAENOBUFS);
    #[cfg(windows)]
    winsock!(WSAEISCONN);
    #[cfg(windows)]
    winsock!(WSAENOTCONN);
    #[cfg(windows)]
    winsock!(WSAESHUTDOWN);
    #[cfg(windows)]
    winsock!(WSAETOOMANYREFS);
    #[cfg(windows)]
    winsock!(WSAETIMEDOUT);
    #[cfg(windows)]
    winsock!(WSAECONNREFUSED);
    #[cfg(windows)]
    winsock!(WSAELOOP);
    #[cfg(windows)]
    winsock!(WSAENAMETOOLONG);
    #[cfg(windows)]
    winsock!(WSAEHOSTDOWN);
    #[cfg(windows)]
    winsock!(WSAEHOSTUNREACH);
    #[cfg(windows)]
    winsock!(WSAENOTEMPTY);
    #[cfg(windows)]
    winsock!(WSAEPROCLIM);
    #[cfg(windows)]
    winsock!(WSAEUSERS);
    #[cfg(windows)]
    winsock!(WSAEDQUOT);
    #[cfg(windows)]
    winsock!(WSAESTALE);
    #[cfg(windows)]
    winsock!(WSAEREMOTE);
    #[cfg(windows)]
    winsock!(WSASYSNOTREADY);
    #[cfg(windows)]
    winsock!(WSAVERNOTSUPPORTED);
    #[cfg(windows)]
    winsock!(WSANOTINITIALISED);
    #[cfg(windows)]
    winsock!(WSAEDISCON);
    #[cfg(windows)]
    winsock!(WSAENOMORE);
    #[cfg(windows)]
    winsock!(WSAECANCELLED);
    #[cfg(windows)]
    winsock!(WSAEINVALIDPROCTABLE);
    #[cfg(windows)]
    winsock!(WSAEINVALIDPROVIDER);
    #[cfg(windows)]
    winsock!(WSAEPROVIDERFAILEDINIT);
    #[cfg(windows)]
    winsock!(WSASYSCALLFAILURE);
    #[cfg(windows)]
    winsock!(WSASERVICE_NOT_FOUND);
    #[cfg(windows)]
    winsock!(WSATYPE_NOT_FOUND);
    #[cfg(windows)]
    winsock!(WSA_E_NO_MORE);
    #[cfg(windows)]
    winsock!(WSA_E_CANCELLED);
    #[cfg(windows)]
    winsock!(WSAEREFUSED);
    group = Group::Priority;
    number!(PRIORITY_LOW, 19);
    number!(PRIORITY_BELOW_NORMAL, 10);
    number!(PRIORITY_NORMAL, 0);
    number!(PRIORITY_ABOVE_NORMAL, -7);
    number!(PRIORITY_HIGH, -14);
    number!(PRIORITY_HIGHEST, -20);
    group = Group::Signals;
    #[cfg(unix)]
    from_libc!(SIGHUP);
    #[cfg(windows)]
    number!(SIGHUP, 1);
    from_libc!(SIGINT);
    #[cfg(unix)]
    from_libc!(SIGQUIT);
    #[cfg(windows)]
    number!(SIGQUIT, 3);
    from_libc!(SIGILL);
    #[cfg(unix)]
    from_libc!(SIGTRAP);
    from_libc!(SIGABRT);
    #[cfg(unix)]
    from_libc!(SIGIOT);
    #[cfg(unix)]
    from_libc!(SIGBUS);
    from_libc!(SIGFPE);
    #[cfg(unix)]
    from_libc!(SIGKILL);
    #[cfg(windows)]
    number!(SIGKILL, 9);
    #[cfg(unix)]
    from_libc!(SIGUSR1);
    from_libc!(SIGSEGV);
    #[cfg(unix)]
    from_libc!(SIGUSR2);
    #[cfg(unix)]
    from_libc!(SIGPIPE);
    #[cfg(unix)]
    from_libc!(SIGALRM);
    from_libc!(SIGTERM);
    #[cfg(unix)]
    from_libc!(SIGCHLD);
    #[cfg(any(target_os = "linux", target_os = "android"))]
    from_libc!(SIGSTKFLT);
    #[cfg(unix)]
    from_libc!(SIGCONT);
    #[cfg(unix)]
    from_libc!(SIGSTOP);
    #[cfg(unix)]
    from_libc!(SIGTSTP);
    #[cfg(windows)]
    number!(SIGBREAK, 21);
    #[cfg(unix)]
    from_libc!(SIGTTIN);
    #[cfg(unix)]
    from_libc!(SIGTTOU);
    #[cfg(unix)]
    from_libc!(SIGURG);
    #[cfg(unix)]
    from_libc!(SIGXCPU);
    #[cfg(unix)]
    from_libc!(SIGXFSZ);
    #[cfg(unix)]
    from_libc!(SIGVTALRM);
    #[cfg(unix)]
    from_libc!(SIGPROF);
    #[cfg(unix)]
    from_libc!(SIGWINCH);
    #[cfg(windows)]
    number!(SIGWINCH, 28);
    #[cfg(unix)]
    from_libc!(SIGIO);
    #[cfg(any(target_os = "linux", target_os = "android"))]
    from_libc!(SIGPOLL);
    #[cfg(any(target_os = "linux", target_os = "android"))]
    from_libc!(SIGPWR);
    #[cfg(any(target_os = "macos", target_os = "freebsd"))]
    from_libc!(SIGINFO);
    #[cfg(unix)]
    from_libc!(SIGSYS);
    #[cfg(any(target_env = "musl", target_os = "android"))]
    number!(SIGUNUSED, libc::SIGSYS);
    group = Group::Fs;
    number!(UV_FS_SYMLINK_DIR, 1);
    number!(UV_FS_SYMLINK_JUNCTION, 2);
    from_libc!(O_RDONLY);
    from_libc!(O_WRONLY);
    from_libc!(O_RDWR);
    number!(UV_DIRENT_UNKNOWN, 0);
    number!(UV_DIRENT_FILE, 1);
    number!(UV_DIRENT_DIR, 2);
    number!(UV_DIRENT_LINK, 3);
    number!(UV_DIRENT_FIFO, 4);
    number!(UV_DIRENT_SOCKET, 5);
    number!(UV_DIRENT_CHAR, 6);
    number!(UV_DIRENT_BLOCK, 7);
    from_libc!(S_IFMT);
    from_libc!(S_IFREG);
    from_libc!(S_IFDIR);
    from_libc!(S_IFCHR);
    #[cfg(unix)]
    from_libc!(S_IFBLK);
    #[cfg(unix)]
    from_libc!(S_IFIFO);
    #[cfg(windows)]
    number!(S_IFIFO, 0x1000);
    #[cfg(unix)]
    from_libc!(S_IFLNK);
    #[cfg(windows)]
    number!(S_IFLNK, 0xA000);
    #[cfg(unix)]
    from_libc!(S_IFSOCK);
    from_libc!(O_CREAT);
    from_libc!(O_EXCL);
    #[cfg(windows)]
    number!(UV_FS_O_FILEMAP, 0x2000_0000);
    #[cfg(not(windows))]
    number!(UV_FS_O_FILEMAP, 0);
    #[cfg(unix)]
    from_libc!(O_NOCTTY);
    from_libc!(O_TRUNC);
    from_libc!(O_APPEND);
    #[cfg(unix)]
    from_libc!(O_DIRECTORY);
    #[cfg(any(target_os = "linux", target_os = "android"))]
    from_libc!(O_NOATIME);
    #[cfg(unix)]
    from_libc!(O_NOFOLLOW);
    #[cfg(unix)]
    from_libc!(O_SYNC);
    #[cfg(unix)]
    from_libc!(O_DSYNC);
    #[cfg(target_os = "macos")]
    from_libc!(O_SYMLINK);
    #[cfg(any(target_os = "linux", target_os = "android", target_os = "freebsd"))]
    from_libc!(O_DIRECT);
    #[cfg(unix)]
    from_libc!(O_NONBLOCK);
    #[cfg(unix)]
    from_libc!(S_IRWXU);
    #[cfg(unix)]
    from_libc!(S_IRUSR);
    #[cfg(windows)]
    number!(S_IRUSR, 0x100);
    #[cfg(unix)]
    from_libc!(S_IWUSR);
    #[cfg(windows)]
    number!(S_IWUSR, 0x80);
    #[cfg(unix)]
    from_libc!(S_IXUSR);
    #[cfg(unix)]
    from_libc!(S_IRWXG);
    #[cfg(unix)]
    from_libc!(S_IRGRP);
    #[cfg(unix)]
    from_libc!(S_IWGRP);
    #[cfg(unix)]
    from_libc!(S_IXGRP);
    #[cfg(unix)]
    from_libc!(S_IRWXO);
    #[cfg(unix)]
    from_libc!(S_IROTH);
    #[cfg(unix)]
    from_libc!(S_IWOTH);
    #[cfg(unix)]
    from_libc!(S_IXOTH);
    #[cfg(unix)]
    from_libc!(F_OK);
    #[cfg(windows)]
    number!(F_OK, 0);
    #[cfg(unix)]
    from_libc!(R_OK);
    #[cfg(windows)]
    number!(R_OK, 4);
    #[cfg(unix)]
    from_libc!(W_OK);
    #[cfg(windows)]
    number!(W_OK, 2);
    #[cfg(unix)]
    from_libc!(X_OK);
    #[cfg(windows)]
    number!(X_OK, 1);
    number!(UV_FS_COPYFILE_EXCL, 1);
    number!(COPYFILE_EXCL, 1);
    number!(UV_FS_COPYFILE_FICLONE, 2);
    number!(COPYFILE_FICLONE, 2);
    number!(UV_FS_COPYFILE_FICLONE_FORCE, 4);
    number!(COPYFILE_FICLONE_FORCE, 4);
    group = Group::OpenSsl;
    number!(OPENSSL_VERSION_NUMBER, 0x1010_107f);
    number!(SSL_OP_ALL, 0x4);
    number!(SSL_OP_ALLOW_NO_DHE_KEX, 0);
    number!(SSL_OP_ALLOW_UNSAFE_LEGACY_RENEGOTIATION, 0);
    number!(SSL_OP_CIPHER_SERVER_PREFERENCE, 0x0040_0000);
    number!(SSL_OP_CISCO_ANYCONNECT, 0);
    number!(SSL_OP_COOKIE_EXCHANGE, 0);
    number!(SSL_OP_CRYPTOPRO_TLSEXT_BUG, 0);
    number!(SSL_OP_DONT_INSERT_EMPTY_FRAGMENTS, 0);
    number!(SSL_OP_LEGACY_SERVER_CONNECT, 0x4);
    number!(SSL_OP_NO_COMPRESSION, 0);
    number!(SSL_OP_NO_ENCRYPT_THEN_MAC, 0);
    number!(SSL_OP_NO_QUERY_MTU, 0x1000);
    number!(SSL_OP_NO_RENEGOTIATION, 0);
    number!(SSL_OP_NO_SESSION_RESUMPTION_ON_RENEGOTIATION, 0);
    number!(SSL_OP_NO_SSLv2, 0);
    number!(SSL_OP_NO_SSLv3, 0);
    number!(SSL_OP_NO_TICKET, 0x4000);
    number!(SSL_OP_NO_TLSv1, 0x0400_0000);
    number!(SSL_OP_NO_TLSv1_1, 0x1000_0000);
    number!(SSL_OP_NO_TLSv1_2, 0x0800_0000);
    number!(SSL_OP_NO_TLSv1_3, 0x2000_0000);
    number!(SSL_OP_PRIORITIZE_CHACHA, 0);
    number!(SSL_OP_TLS_ROLLBACK_BUG, 0);
    group = Group::Tls;
    number!(ENGINE_METHOD_RSA, 0x0001);
    number!(ENGINE_METHOD_DSA, 0x0002);
    number!(ENGINE_METHOD_DH, 0x0004);
    number!(ENGINE_METHOD_RAND, 0x0008);
    number!(ENGINE_METHOD_CIPHERS, 0x0040);
    number!(ENGINE_METHOD_DIGESTS, 0x0080);
    number!(ENGINE_METHOD_PKEY_METHS, 0x0200);
    number!(ENGINE_METHOD_PKEY_ASN1_METHS, 0x0400);
    number!(ENGINE_METHOD_EC, 0x0800);
    number!(ENGINE_METHOD_ALL, 0xFFFF);
    number!(ENGINE_METHOD_NONE, 0x0000);
    number!(DH_CHECK_P_NOT_SAFE_PRIME, 0x02);
    number!(DH_CHECK_P_NOT_PRIME, 0x01);
    number!(DH_UNABLE_TO_CHECK_GENERATOR, 0x04);
    number!(DH_NOT_SUITABLE_GENERATOR, 0x08);
    number!(RSA_PKCS1_PADDING, 1);
    number!(RSA_NO_PADDING, 3);
    number!(RSA_PKCS1_OAEP_PADDING, 4);
    number!(RSA_X931_PADDING, 5);
    number!(RSA_PKCS1_PSS_PADDING, 6);
    number!(RSA_PSS_SALTLEN_DIGEST, -1);
    number!(RSA_PSS_SALTLEN_MAX_SIGN, -2);
    number!(RSA_PSS_SALTLEN_AUTO, -2);
    text!(defaultCoreCipherList, DEFAULT_CIPHER_LIST);
    text!(defaultCipherList, DEFAULT_CIPHER_LIST);
    number!(TLS1_VERSION, 0x0301);
    number!(TLS1_1_VERSION, 0x0302);
    number!(TLS1_2_VERSION, 0x0303);
    number!(TLS1_3_VERSION, 0x0304);
    number!(POINT_CONVERSION_COMPRESSED, 2);
    number!(POINT_CONVERSION_UNCOMPRESSED, 4);
    number!(POINT_CONVERSION_HYBRID, 6);
    group = Group::OldOpenSsl;
    number!(SSL_OP_MICROSOFT_SESS_ID_BUG, 0);
    number!(SSL_OP_NETSCAPE_CHALLENGE_BUG, 0);
    number!(SSL_OP_NETSCAPE_REUSE_CIPHER_CHANGE_BUG, 0);
    number!(SSL_OP_SSLREF2_REUSE_CERT_TYPE_BUG, 0);
    number!(SSL_OP_MICROSOFT_BIG_SSLV3_BUFFER, 0);
    number!(SSL_OP_MSIE_SSLV2_RSA_PADDING, 0);
    number!(SSL_OP_SSLEAY_080_CLIENT_DH_BUG, 0);
    number!(SSL_OP_TLS_D5_BUG, 0);
    number!(SSL_OP_TLS_BLOCK_PADDING_BUG, 0);
    number!(SSL_OP_SINGLE_ECDH_USE, 0);
    number!(SSL_OP_SINGLE_DH_USE, 0);
    number!(SSL_OP_EPHEMERAL_RSA, 0);
    number!(SSL_OP_PKCS1_CHECK_1, 0);
    number!(SSL_OP_PKCS1_CHECK_2, 0);
    number!(SSL_OP_NETSCAPE_CA_DN_BUG, 0);
    number!(SSL_OP_NETSCAPE_DEMO_CIPHER_CHANGE_BUG, 0);
    group = Group::Fs;
    number!(EXTENSIONLESS_FORMAT_JAVASCRIPT, 0);
    number!(EXTENSIONLESS_FORMAT_WASM, 1);
}

/// `zlib` of `process.binding("constants")`.
pub(crate) const ZLIB: [(&str, f64); 171] = [
    ("Z_NO_FLUSH", 0.0),
    ("Z_PARTIAL_FLUSH", 1.0),
    ("Z_SYNC_FLUSH", 2.0),
    ("Z_FULL_FLUSH", 3.0),
    ("Z_FINISH", 4.0),
    ("Z_BLOCK", 5.0),
    ("Z_OK", 0.0),
    ("Z_STREAM_END", 1.0),
    ("Z_NEED_DICT", 2.0),
    ("Z_ERRNO", -1.0),
    ("Z_STREAM_ERROR", -2.0),
    ("Z_DATA_ERROR", -3.0),
    ("Z_MEM_ERROR", -4.0),
    ("Z_BUF_ERROR", -5.0),
    ("Z_VERSION_ERROR", -6.0),
    ("Z_NO_COMPRESSION", 0.0),
    ("Z_BEST_SPEED", 1.0),
    ("Z_BEST_COMPRESSION", 9.0),
    ("Z_DEFAULT_COMPRESSION", -1.0),
    ("Z_FILTERED", 1.0),
    ("Z_HUFFMAN_ONLY", 2.0),
    ("Z_RLE", 3.0),
    ("Z_FIXED", 4.0),
    ("Z_DEFAULT_STRATEGY", 0.0),
    ("ZLIB_VERNUM", 4897.0),
    ("DEFLATE", 1.0),
    ("INFLATE", 2.0),
    ("GZIP", 3.0),
    ("GUNZIP", 4.0),
    ("DEFLATERAW", 5.0),
    ("INFLATERAW", 6.0),
    ("UNZIP", 7.0),
    ("BROTLI_DECODE", 8.0),
    ("BROTLI_ENCODE", 9.0),
    ("ZSTD_COMPRESS", 10.0),
    ("ZSTD_DECOMPRESS", 11.0),
    ("Z_MIN_WINDOWBITS", 8.0),
    ("Z_MAX_WINDOWBITS", 15.0),
    ("Z_DEFAULT_WINDOWBITS", 15.0),
    ("Z_MIN_CHUNK", 64.0),
    ("Z_MAX_CHUNK", f64::INFINITY),
    ("Z_DEFAULT_CHUNK", 16384.0),
    ("Z_MIN_MEMLEVEL", 1.0),
    ("Z_MAX_MEMLEVEL", 9.0),
    ("Z_DEFAULT_MEMLEVEL", 8.0),
    ("Z_MIN_LEVEL", -1.0),
    ("Z_MAX_LEVEL", 9.0),
    ("Z_DEFAULT_LEVEL", -1.0),
    ("BROTLI_OPERATION_PROCESS", 0.0),
    ("BROTLI_OPERATION_FLUSH", 1.0),
    ("BROTLI_OPERATION_FINISH", 2.0),
    ("BROTLI_OPERATION_EMIT_METADATA", 3.0),
    ("BROTLI_PARAM_MODE", 0.0),
    ("BROTLI_MODE_GENERIC", 0.0),
    ("BROTLI_MODE_TEXT", 1.0),
    ("BROTLI_MODE_FONT", 2.0),
    ("BROTLI_DEFAULT_MODE", 0.0),
    ("BROTLI_PARAM_QUALITY", 1.0),
    ("BROTLI_MIN_QUALITY", 0.0),
    ("BROTLI_MAX_QUALITY", 11.0),
    ("BROTLI_DEFAULT_QUALITY", 11.0),
    ("BROTLI_PARAM_LGWIN", 2.0),
    ("BROTLI_MIN_WINDOW_BITS", 10.0),
    ("BROTLI_MAX_WINDOW_BITS", 24.0),
    ("BROTLI_LARGE_MAX_WINDOW_BITS", 30.0),
    ("BROTLI_DEFAULT_WINDOW", 22.0),
    ("BROTLI_PARAM_LGBLOCK", 3.0),
    ("BROTLI_MIN_INPUT_BLOCK_BITS", 16.0),
    ("BROTLI_MAX_INPUT_BLOCK_BITS", 24.0),
    ("BROTLI_PARAM_DISABLE_LITERAL_CONTEXT_MODELING", 4.0),
    ("BROTLI_PARAM_SIZE_HINT", 5.0),
    ("BROTLI_PARAM_LARGE_WINDOW", 6.0),
    ("BROTLI_PARAM_NPOSTFIX", 7.0),
    ("BROTLI_PARAM_NDIRECT", 8.0),
    ("BROTLI_DECODER_RESULT_ERROR", 0.0),
    ("BROTLI_DECODER_RESULT_SUCCESS", 1.0),
    ("BROTLI_DECODER_RESULT_NEEDS_MORE_INPUT", 2.0),
    ("BROTLI_DECODER_RESULT_NEEDS_MORE_OUTPUT", 3.0),
    ("BROTLI_DECODER_PARAM_DISABLE_RING_BUFFER_REALLOCATION", 0.0),
    ("BROTLI_DECODER_PARAM_LARGE_WINDOW", 1.0),
    ("BROTLI_DECODER_NO_ERROR", 0.0),
    ("BROTLI_DECODER_SUCCESS", 1.0),
    ("BROTLI_DECODER_NEEDS_MORE_INPUT", 2.0),
    ("BROTLI_DECODER_NEEDS_MORE_OUTPUT", 3.0),
    ("BROTLI_DECODER_ERROR_FORMAT_EXUBERANT_NIBBLE", -1.0),
    ("BROTLI_DECODER_ERROR_FORMAT_RESERVED", -2.0),
    ("BROTLI_DECODER_ERROR_FORMAT_EXUBERANT_META_NIBBLE", -3.0),
    ("BROTLI_DECODER_ERROR_FORMAT_SIMPLE_HUFFMAN_ALPHABET", -4.0),
    ("BROTLI_DECODER_ERROR_FORMAT_SIMPLE_HUFFMAN_SAME", -5.0),
    ("BROTLI_DECODER_ERROR_FORMAT_CL_SPACE", -6.0),
    ("BROTLI_DECODER_ERROR_FORMAT_HUFFMAN_SPACE", -7.0),
    ("BROTLI_DECODER_ERROR_FORMAT_CONTEXT_MAP_REPEAT", -8.0),
    ("BROTLI_DECODER_ERROR_FORMAT_BLOCK_LENGTH_1", -9.0),
    ("BROTLI_DECODER_ERROR_FORMAT_BLOCK_LENGTH_2", -10.0),
    ("BROTLI_DECODER_ERROR_FORMAT_TRANSFORM", -11.0),
    ("BROTLI_DECODER_ERROR_FORMAT_DICTIONARY", -12.0),
    ("BROTLI_DECODER_ERROR_FORMAT_WINDOW_BITS", -13.0),
    ("BROTLI_DECODER_ERROR_FORMAT_PADDING_1", -14.0),
    ("BROTLI_DECODER_ERROR_FORMAT_PADDING_2", -15.0),
    ("BROTLI_DECODER_ERROR_FORMAT_DISTANCE", -16.0),
    ("BROTLI_DECODER_ERROR_FORMAT_BLOCK_SWITCH", -17.0),
    ("BROTLI_DECODER_ERROR_DICTIONARY_NOT_SET", -19.0),
    ("BROTLI_DECODER_ERROR_INVALID_ARGUMENTS", -20.0),
    ("BROTLI_DECODER_ERROR_ALLOC_CONTEXT_MODES", -21.0),
    ("BROTLI_DECODER_ERROR_ALLOC_TREE_GROUPS", -22.0),
    ("BROTLI_DECODER_ERROR_ALLOC_CONTEXT_MAP", -25.0),
    ("BROTLI_DECODER_ERROR_ALLOC_RING_BUFFER_1", -26.0),
    ("BROTLI_DECODER_ERROR_ALLOC_RING_BUFFER_2", -27.0),
    ("BROTLI_DECODER_ERROR_ALLOC_BLOCK_TYPE_TREES", -30.0),
    ("BROTLI_DECODER_ERROR_UNREACHABLE", -31.0),
    ("ZSTD_e_continue", 0.0),
    ("ZSTD_e_flush", 1.0),
    ("ZSTD_e_end", 2.0),
    ("ZSTD_fast", 1.0),
    ("ZSTD_dfast", 2.0),
    ("ZSTD_greedy", 3.0),
    ("ZSTD_lazy", 4.0),
    ("ZSTD_lazy2", 5.0),
    ("ZSTD_btlazy2", 6.0),
    ("ZSTD_btopt", 7.0),
    ("ZSTD_btultra", 8.0),
    ("ZSTD_btultra2", 9.0),
    ("ZSTD_c_compressionLevel", 100.0),
    ("ZSTD_c_windowLog", 101.0),
    ("ZSTD_c_hashLog", 102.0),
    ("ZSTD_c_chainLog", 103.0),
    ("ZSTD_c_searchLog", 104.0),
    ("ZSTD_c_minMatch", 105.0),
    ("ZSTD_c_targetLength", 106.0),
    ("ZSTD_c_strategy", 107.0),
    ("ZSTD_c_enableLongDistanceMatching", 160.0),
    ("ZSTD_c_ldmHashLog", 161.0),
    ("ZSTD_c_ldmMinMatch", 162.0),
    ("ZSTD_c_ldmBucketSizeLog", 163.0),
    ("ZSTD_c_ldmHashRateLog", 164.0),
    ("ZSTD_c_contentSizeFlag", 200.0),
    ("ZSTD_c_checksumFlag", 201.0),
    ("ZSTD_c_dictIDFlag", 202.0),
    ("ZSTD_c_nbWorkers", 400.0),
    ("ZSTD_c_jobSize", 401.0),
    ("ZSTD_c_overlapLog", 402.0),
    ("ZSTD_d_windowLogMax", 100.0),
    ("ZSTD_CLEVEL_DEFAULT", 3.0),
    ("ZSTD_error_no_error", 0.0),
    ("ZSTD_error_GENERIC", 1.0),
    ("ZSTD_error_prefix_unknown", 10.0),
    ("ZSTD_error_version_unsupported", 12.0),
    ("ZSTD_error_frameParameter_unsupported", 14.0),
    ("ZSTD_error_frameParameter_windowTooLarge", 16.0),
    ("ZSTD_error_corruption_detected", 20.0),
    ("ZSTD_error_checksum_wrong", 22.0),
    ("ZSTD_error_literals_headerWrong", 24.0),
    ("ZSTD_error_dictionary_corrupted", 30.0),
    ("ZSTD_error_dictionary_wrong", 32.0),
    ("ZSTD_error_dictionaryCreation_failed", 34.0),
    ("ZSTD_error_parameter_unsupported", 40.0),
    ("ZSTD_error_parameter_combination_unsupported", 41.0),
    ("ZSTD_error_parameter_outOfBound", 42.0),
    ("ZSTD_error_tableLog_tooLarge", 44.0),
    ("ZSTD_error_maxSymbolValue_tooLarge", 46.0),
    ("ZSTD_error_maxSymbolValue_tooSmall", 48.0),
    ("ZSTD_error_stabilityCondition_notRespected", 50.0),
    ("ZSTD_error_stage_wrong", 60.0),
    ("ZSTD_error_init_missing", 62.0),
    ("ZSTD_error_memory_allocation", 64.0),
    ("ZSTD_error_workSpace_tooSmall", 66.0),
    ("ZSTD_error_dstSize_tooSmall", 70.0),
    ("ZSTD_error_srcSize_wrong", 72.0),
    ("ZSTD_error_dstBuffer_null", 74.0),
    ("ZSTD_error_noForwardProgress_destFull", 80.0),
    ("ZSTD_error_noForwardProgress_inputEmpty", 82.0),
];

/// `trace` of `process.binding("constants")`.
pub(crate) const TRACE: [(&str, f64); 26] = [
    ("TRACE_EVENT_PHASE_BEGIN", 66.0),
    ("TRACE_EVENT_PHASE_END", 69.0),
    ("TRACE_EVENT_PHASE_COMPLETE", 88.0),
    ("TRACE_EVENT_PHASE_INSTANT", 73.0),
    ("TRACE_EVENT_PHASE_ASYNC_BEGIN", 83.0),
    ("TRACE_EVENT_PHASE_ASYNC_STEP_INTO", 84.0),
    ("TRACE_EVENT_PHASE_ASYNC_STEP_PAST", 112.0),
    ("TRACE_EVENT_PHASE_ASYNC_END", 70.0),
    ("TRACE_EVENT_PHASE_NESTABLE_ASYNC_BEGIN", 98.0),
    ("TRACE_EVENT_PHASE_NESTABLE_ASYNC_END", 101.0),
    ("TRACE_EVENT_PHASE_NESTABLE_ASYNC_INSTANT", 110.0),
    ("TRACE_EVENT_PHASE_FLOW_BEGIN", 115.0),
    ("TRACE_EVENT_PHASE_FLOW_STEP", 116.0),
    ("TRACE_EVENT_PHASE_FLOW_END", 102.0),
    ("TRACE_EVENT_PHASE_METADATA", 77.0),
    ("TRACE_EVENT_PHASE_COUNTER", 67.0),
    ("TRACE_EVENT_PHASE_SAMPLE", 80.0),
    ("TRACE_EVENT_PHASE_CREATE_OBJECT", 78.0),
    ("TRACE_EVENT_PHASE_SNAPSHOT_OBJECT", 79.0),
    ("TRACE_EVENT_PHASE_DELETE_OBJECT", 68.0),
    ("TRACE_EVENT_PHASE_MEMORY_DUMP", 118.0),
    ("TRACE_EVENT_PHASE_MARK", 82.0),
    ("TRACE_EVENT_PHASE_CLOCK_SYNC", 99.0),
    ("TRACE_EVENT_PHASE_ENTER_CONTEXT", 40.0),
    ("TRACE_EVENT_PHASE_LEAVE_CONTEXT", 41.0),
    ("TRACE_EVENT_PHASE_LINK_IDS", 61.0),
];
