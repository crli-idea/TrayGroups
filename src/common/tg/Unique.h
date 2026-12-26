#pragma once
#include <utility>

namespace tg {
// 独占资源。Empty 是移交所有权后的空值；有多个无效值时可额外指定有效性判断。
template <class T, auto Close, T Empty = T{}, auto Valid = nullptr> class Unique {
    T value;

  public:
    explicit Unique(T h = Empty) : value(h) {}
    ~Unique() { Reset(); }
    Unique(Unique&& other) noexcept : value(other.Release()) {}
    Unique& operator=(Unique&& other) noexcept {
        if (this != &other)
            Reset(other.Release());
        return *this;
    }
    Unique& operator=(T h) {
        Reset(h);
        return *this;
    }
             operator T() const { return value; }
    explicit operator bool() const {
        if constexpr (Valid != nullptr)
            return Valid(value);
        return value != Empty;
    }
    T    Release() { return std::exchange(value, Empty); }
    void Reset(T h = Empty) {
        if (value == h)
            return;
        if (*this)
            Close(value);
        value = h;
    }
};
} // namespace tg
