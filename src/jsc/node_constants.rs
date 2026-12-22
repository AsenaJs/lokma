//! The names and values of `require("node:constants")`, in the order Node lists them.
//!
//! What the C library defines comes from `libc`. BoringSSL is the same everywhere: its values are
//! those of `vendor/boringssl/include/openssl`. Where the Windows CRT lacks a name, the value is
//! libuv's (`uv/win.h`).

#[derive(Clone, Copy)]
pub(crate) enum Constant {
    Number(f64),
    Text(&'static str),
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
pub(crate) fn for_each(put: &mut dyn FnMut(&'static str, Constant)) {
    macro_rules! number {
        ($name:ident, $value:expr) => {
            put(stringify!($name), Constant::Number($value as f64))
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
            put(stringify!($name), Constant::Text($value))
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
    number!(PRIORITY_LOW, 19);
    number!(PRIORITY_BELOW_NORMAL, 10);
    number!(PRIORITY_NORMAL, 0);
    number!(PRIORITY_ABOVE_NORMAL, -7);
    number!(PRIORITY_HIGH, -14);
    number!(PRIORITY_HIGHEST, -20);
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
    number!(EXTENSIONLESS_FORMAT_JAVASCRIPT, 0);
    number!(EXTENSIONLESS_FORMAT_WASM, 1);
}
