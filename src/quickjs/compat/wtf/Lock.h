#pragma once

#include <mutex>

namespace WTF {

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
