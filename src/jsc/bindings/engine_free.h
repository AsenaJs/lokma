#pragma once

#define HAVE_CONFIG_H 1

#define OS(NAME) (defined LOKMA_OS_##NAME && LOKMA_OS_##NAME)
#define CPU(NAME) (defined LOKMA_CPU_##NAME && LOKMA_CPU_##NAME)
#define COMPILER(NAME) (defined LOKMA_COMPILER_##NAME && LOKMA_COMPILER_##NAME)
#define ENABLE(NAME) (defined ENABLE_##NAME && ENABLE_##NAME)
#define USE(NAME) (defined USE_##NAME && USE_##NAME)
#define BUSE(NAME) (defined BUSE_##NAME && BUSE_##NAME)
#define HAVE(NAME) (defined HAVE_##NAME && HAVE_##NAME)

#if defined(_WIN32)
#define LOKMA_OS_WINDOWS 1
#elif defined(__APPLE__)
#define LOKMA_OS_DARWIN 1
#define LOKMA_OS_MACOS 1
#define LOKMA_OS_UNIX 1
#elif defined(__ANDROID__)
#define LOKMA_OS_ANDROID 1
#define LOKMA_OS_LINUX 1
#define LOKMA_OS_UNIX 1
#elif defined(__linux__)
#define LOKMA_OS_LINUX 1
#define LOKMA_OS_UNIX 1
#elif defined(__FreeBSD__)
#define LOKMA_OS_FREEBSD 1
#define LOKMA_OS_UNIX 1
#endif

#if defined(__x86_64__) || defined(_M_X64)
#define LOKMA_CPU_X86_64 1
#elif defined(__aarch64__) || defined(_M_ARM64)
#define LOKMA_CPU_ARM64 1
#endif

#if defined(__clang__)
#define LOKMA_COMPILER_CLANG 1
#endif
#if defined(_MSC_VER)
#define LOKMA_COMPILER_MSVC 1
#endif

#if defined(__SANITIZE_ADDRESS__)
#define ASAN_ENABLED 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define ASAN_ENABLED 1
#endif
#endif
#ifndef ASAN_ENABLED
#define ASAN_ENABLED 0
#endif

#ifndef ASSERT_ENABLED
#define ASSERT_ENABLED 0
#endif

#define ALWAYS_INLINE inline __attribute__((__always_inline__))
#define NEVER_INLINE __attribute__((__noinline__))
#define UNUSED_PARAM(variable) (void)variable

#if ASAN_ENABLED
#define SUPPRESS_ASAN __attribute__((no_sanitize_address))
#else
#define SUPPRESS_ASAN
#endif

#if defined(_WIN32)
#define JS_EXPORT __declspec(dllexport)
#else
#define JS_EXPORT __attribute__((visibility("default")))
#endif
#define JS_EXPORT_PRIVATE
#define WTF_EXPORT_PRIVATE
#define BUN_EXPORT JS_EXPORT

#ifdef __cplusplus
#include <cerrno>
#include <climits>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <utility>

namespace Bun {
[[noreturn]] NEVER_INLINE inline void reportFailedAssertion(const char* file, int line, const char* assertion)
{
    fprintf(stderr, "ASSERTION FAILED: %s\n%s:%d\n", assertion, file, line);
    abort();
}
}

#define RELEASE_ASSERT(assertion, ...) \
    ((assertion) ? (void)0 : ::Bun::reportFailedAssertion(__FILE__, __LINE__, #assertion))
#define RELEASE_ASSERT_NOT_REACHED(...) ::Bun::reportFailedAssertion(__FILE__, __LINE__, "NOT REACHED")

#if ASSERT_ENABLED
#define ASSERT(assertion, ...) RELEASE_ASSERT(assertion)
#define ASSERT_NOT_REACHED(...) RELEASE_ASSERT_NOT_REACHED()
#define ASSERT_NOT_REACHED_WITH_MESSAGE(...) RELEASE_ASSERT_NOT_REACHED()
#define ASSERT_UNUSED(variable, assertion) ASSERT(assertion)
#else
#define ASSERT(assertion, ...) ((void)0)
#define ASSERT_NOT_REACHED(...) ((void)0)
#define ASSERT_NOT_REACHED_WITH_MESSAGE(...) ((void)0)
#define ASSERT_UNUSED(variable, assertion) ((void)variable)
#endif

#define WTF_MAKE_NONCOPYABLE(ClassName)    \
private:                                   \
    ClassName(const ClassName&) = delete;  \
    ClassName& operator=(const ClassName&) = delete
#endif

#if defined(_WIN32)
#include <stdint.h>
typedef intptr_t ssize_t;
#endif

#define ZIG_EXPORT(...)
#define ZIG_NONNULL
