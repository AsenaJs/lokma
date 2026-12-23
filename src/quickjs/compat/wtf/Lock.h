#pragma once

#include <mutex>

namespace lokma_wtf {

using Lock = std::mutex;

class Locker {
public:
    explicit Locker(Lock &lock)
        : held(lock)
    {
    }

private:
    std::lock_guard<Lock> held;
};

}

namespace WTF = lokma_wtf;
