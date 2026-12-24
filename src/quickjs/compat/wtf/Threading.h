#pragma once

#include <cstddef>
#include <new>

extern "C" size_t lk_ram_size(void);

namespace lokma_wtf {

class ThreadSuspendLocker {
public:
    ThreadSuspendLocker() {}
};

inline size_t ramSize()
{
    return lk_ram_size();
}

}

namespace WTF = lokma_wtf;
