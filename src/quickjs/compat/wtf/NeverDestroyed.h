#pragma once

#include <new>

namespace WTF {

template<typename T>
class NeverDestroyed {
public:
    NeverDestroyed() { new (storage) T(); }
    T &get() { return *std::launder(reinterpret_cast<T *>(storage)); }

private:
    alignas(T) unsigned char storage[sizeof(T)];
};

}

using WTF::NeverDestroyed;
