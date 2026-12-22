#pragma once

#if !defined(LOKMA_QUICKJS)
#include <wtf/Vector.h>

namespace uWS {
template<typename T, size_t inlineCapacity = 0>
using Vector = WTF::Vector<T, inlineCapacity>;

using WTF::map;
}
#else
#include <algorithm>
#include <cstddef>
#include <iterator>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

#include "engine_free.h"

namespace uWS {

template<typename T, size_t inlineCapacity = 0>
class Vector {
public:
    size_t size() const { return items.size(); }
    bool isEmpty() const { return items.empty(); }

    T &operator[](size_t index) {
        ASSERT(index < items.size());
        return items[index];
    }
    T &last() {
        ASSERT(!items.empty());
        return items.back();
    }

    auto begin() { return items.begin(); }
    auto end() { return items.end(); }
    auto rbegin() { return items.rbegin(); }
    auto rend() { return items.rend(); }

    std::span<const T> span() const { return items; }
    std::span<T> mutableSpan() { return items; }

    void append(T &&item) {
        reserveInline();
        items.push_back(std::move(item));
    }
    void append(std::span<const T> added) { items.insert(items.end(), added.begin(), added.end()); }

    T takeLast() {
        T item = std::move(last());
        items.pop_back();
        return item;
    }

    void grow(size_t size) {
        ASSERT(size >= items.size());
        reserveInline();
        items.resize(size);
    }
    void shrink(size_t size) {
        ASSERT(size <= items.size());
        items.erase(items.begin() + (std::ptrdiff_t) size, items.end());
    }
    void clear() { std::vector<T>().swap(items); }

    void removeAt(size_t position, size_t length = 1) {
        ASSERT(position <= items.size() && length <= items.size() - position);
        auto first = items.begin() + (std::ptrdiff_t) position;
        items.erase(first, first + (std::ptrdiff_t) length);
    }

    template<typename Matcher>
    size_t findIf(const Matcher &matches) const {
        auto found = std::find_if(items.begin(), items.end(), matches);
        return found == items.end() ? (size_t) -1 : (size_t) std::distance(items.begin(), found);
    }

private:
    void reserveInline() {
        if (items.capacity() < inlineCapacity) items.reserve(inlineCapacity);
    }

    std::vector<T> items;
};

template<typename T, size_t inlineCapacity, typename Mapper>
auto map(Vector<T, inlineCapacity> &source, const Mapper &mapper) {
    Vector<std::decay_t<std::invoke_result_t<const Mapper &, T &>>> mapped;
    for (T &item : source) mapped.append(mapper(item));
    return mapped;
}

}
#endif
