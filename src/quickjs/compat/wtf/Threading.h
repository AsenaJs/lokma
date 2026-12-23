#pragma once

#include <cstddef>
#include <new>
#include <unistd.h>

namespace lokma_wtf {

class ThreadSuspendLocker {
public:
    ThreadSuspendLocker() {}
};

inline size_t ramSize()
{
    long pages = sysconf(_SC_PHYS_PAGES);
    long pageSize = sysconf(_SC_PAGESIZE);
    return pages > 0 && pageSize > 0 ? static_cast<size_t>(pages) * static_cast<size_t>(pageSize) : 0;
}

}

namespace WTF = lokma_wtf;
