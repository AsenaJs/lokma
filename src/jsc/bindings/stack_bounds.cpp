#include "root.h"
#include <algorithm>

#if OS(WINDOWS)
#include <windows.h>
#else
#include <pthread.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#if OS(FREEBSD)
#include <pthread_np.h>
#endif
#endif

static thread_local void* endOfStack = nullptr;

#if !OS(WINDOWS)
static constexpr size_t defaultSizeOfMainStack = 8 * 1024 * 1024;

static size_t limitOfMainStack(uintptr_t top)
{
    rlimit limit;
    if (getrlimit(RLIMIT_STACK, &limit) || limit.rlim_cur == RLIM_INFINITY || limit.rlim_cur >= top)
        return defaultSizeOfMainStack;
    return static_cast<size_t>(limit.rlim_cur);
}
#endif

#if OS(LINUX) || OS(FREEBSD)
static bool findStack(uintptr_t& end, size_t& size)
{
    pthread_attr_t attributes;
#if OS(FREEBSD)
    if (pthread_attr_init(&attributes))
        return false;
    bool isFound = !pthread_attr_get_np(pthread_self(), &attributes);
#else
    if (pthread_getattr_np(pthread_self(), &attributes))
        return false;
    bool isFound = true;
#endif
    void* address = nullptr;
    isFound = isFound && !pthread_attr_getstack(&attributes, &address, &size);
    pthread_attr_destroy(&attributes);
    end = reinterpret_cast<uintptr_t>(address);
    return isFound;
}
#endif

static void* findEndOfStack()
{
#if OS(WINDOWS)
    ULONG_PTR low = 0;
    ULONG_PTR high = 0;
    GetCurrentThreadStackLimits(&low, &high);
    return reinterpret_cast<void*>(low);
#elif OS(DARWIN)
    pthread_t thread = pthread_self();
    uintptr_t top = reinterpret_cast<uintptr_t>(pthread_get_stackaddr_np(thread));
    return reinterpret_cast<void*>(top - (pthread_main_np() ? limitOfMainStack(top) : pthread_get_stacksize_np(thread)));
#else
    uintptr_t end = 0;
    size_t size = 0;
    bool isFound = findStack(end, size);
#if OS(LINUX)
    if (getpid() == static_cast<pid_t>(syscall(SYS_gettid))) {
        uintptr_t here = reinterpret_cast<uintptr_t>(__builtin_frame_address(0));
        if (!isFound)
            return reinterpret_cast<void*>(here - limitOfMainStack(here) / 2);
        uintptr_t top = end + size;
        size_t limit = limitOfMainStack(top);
#if defined(__GLIBC__)
        limit = std::min(limit, size);
#endif
        size_t page = static_cast<size_t>(sysconf(_SC_PAGESIZE));
        return reinterpret_cast<void*>(top - (limit > page ? limit - page : limit));
    }
#endif
    RELEASE_ASSERT(isFound);
    return reinterpret_cast<void*>(end);
#endif
}

extern "C" void Bun__StackCheck__initialize()
{
    if (!endOfStack)
        endOfStack = findEndOfStack();
}

extern "C" void* Bun__StackCheck__getMaxStack()
{
    return endOfStack;
}
