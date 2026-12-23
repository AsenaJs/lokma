#pragma once

#include <new>

namespace lokma_wtf {

template<typename T>
class NeverDestroyed {
public:
    NeverDestroyed() { new (storage) T(); }
    T &get() { return *std::launder(reinterpret_cast<T *>(storage)); }

private:
    alignas(T) unsigned char storage[sizeof(T)];
};

}

namespace WTF = lokma_wtf;

using WTF::NeverDestroyed;
