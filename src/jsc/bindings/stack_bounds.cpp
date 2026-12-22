#include "root.h"

#if defined(LOKMA_QUICKJS)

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

static void* findEndOfStack()
{
#if OS(WINDOWS)
    ULONG_PTR low = 0;
    ULONG_PTR high = 0;
    GetCurrentThreadStackLimits(&low, &high);
    return reinterpret_cast<void*>(low);
#elif OS(DARWIN)
    pthread_t thread = pthread_self();
    char* origin = static_cast<char*>(pthread_get_stackaddr_np(thread));
    rlimit limit;
    if (pthread_main_np() && !getrlimit(RLIMIT_STACK, &limit))
        return origin - (limit.rlim_cur == RLIM_INFINITY ? size_t { 8 } << 20 : static_cast<size_t>(limit.rlim_cur));
    return origin - pthread_get_stacksize_np(thread);
#else
    void* end = nullptr;
    size_t size = 0;
    pthread_attr_t attributes;
#if OS(FREEBSD)
    pthread_attr_init(&attributes);
    int result = pthread_attr_get_np(pthread_self(), &attributes);
#else
    int result = pthread_getattr_np(pthread_self(), &attributes);
#endif
    RELEASE_ASSERT(!result);
    pthread_attr_getstack(&attributes, &end, &size);
    pthread_attr_destroy(&attributes);
#if OS(LINUX)
    rlimit limit;
    if (getpid() == static_cast<pid_t>(syscall(SYS_gettid)) && !getrlimit(RLIMIT_STACK, &limit)) {
        size_t sizeOfMain = limit.rlim_cur == RLIM_INFINITY ? size_t { 8 } << 20 : static_cast<size_t>(limit.rlim_cur);
        return static_cast<char*>(end) + size - (sizeOfMain - static_cast<size_t>(sysconf(_SC_PAGESIZE)));
    }
#endif
    return end;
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

#endif
