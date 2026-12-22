#pragma once
#include <windows.h>

#include <utility>
// 仅封装所有权，不创建线程、不维护全局缓存。借用的系统句柄不能交给这些对象。
namespace NativeHandles {
// 不同 Win32 资源共用移动和重置语义。仅图标允许显式复制底层资源。
template <class T, auto Close> class Unique {
    T value;

  public:
    explicit Unique(T h = nullptr) : value(h) {}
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
    explicit operator bool() const { return value && value != INVALID_HANDLE_VALUE; }
    T        Release() { return std::exchange(value, nullptr); }
    void     Reset(T h = nullptr) {
        if (value == h)
            return;
        if (*this)
            Close(value);
        value = h;
    }
};
using Handle    = Unique<HANDLE, CloseHandle>;
using GdiObject = Unique<HGDIOBJ, DeleteObject>;
inline void ReleaseScreen(HDC dc) {
    ReleaseDC(nullptr, dc);
}
struct ScreenDC : Unique<HDC, ReleaseScreen> {
    ScreenDC() : Unique(GetDC(nullptr)) {}
};
struct MemoryDC : Unique<HDC, DeleteDC> {
    explicit MemoryDC(HDC dc) : Unique(dc ? CreateCompatibleDC(dc) : nullptr) {}
};
struct Icon : Unique<HICON, DestroyIcon> {
    Icon(HICON h = nullptr) : Unique(h) {}
    Icon(const Icon& other) : Unique(other ? CopyIcon(other) : nullptr) {}
    Icon(Icon&&) noexcept            = default;
    Icon& operator=(Icon&&) noexcept = default;
    Icon& operator=(const Icon& other) {
        if (this != &other)
            Reset(other ? CopyIcon(other) : nullptr);
        return *this;
    }
    using Unique::operator=;
};
inline HBITMAP Dib(HDC dc, int width, int rows, WORD bits, void** pixels) {
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -rows, 1, bits, BI_RGB, 0, 0, 0, 0, 0};
    return CreateDIBSection(dc, &info, DIB_RGB_COLORS, pixels, nullptr, 0);
}
class Selection {
    HDC     dc;
    HGDIOBJ previous;

  public:
    Selection(HDC target, HGDIOBJ object) : dc(target), previous(SelectObject(target, object)) {}
    ~Selection() {
        if (previous && previous != HGDI_ERROR)
            SelectObject(dc, previous);
    }
    Selection(const Selection&)            = delete;
    Selection& operator=(const Selection&) = delete;
    bool       Valid() const { return previous && previous != HGDI_ERROR; }
};
class RemoteBuffer {
    HANDLE process; // 借用；声明顺序保证进程句柄晚于缓冲区释放。
    void*  value;

  public:
    RemoteBuffer(HANDLE target, SIZE_T bytes)
        : process(target), value(VirtualAllocEx(target, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE)) {}
    ~RemoteBuffer() {
        if (value)
            VirtualFreeEx(process, value, 0, MEM_RELEASE);
    }
    RemoteBuffer(const RemoteBuffer&)            = delete;
    RemoteBuffer& operator=(const RemoteBuffer&) = delete;
    void*         Get() const { return value; }
};
} // namespace NativeHandles
