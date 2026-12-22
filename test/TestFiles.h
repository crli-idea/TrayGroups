#pragma once
#include "../src/common/TraySupport.h"

// 测试夹具和报告可以直接覆盖。程序配置和恢复记录必须使用原子替换。
namespace TraySupport {
inline bool WriteText(const std::wstring& path, const std::wstring& text) {
    NativeHandles::Handle h(CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr));
    auto                  bytes = Utf8(text);
    return h && WriteAll(h, bytes.data(), (DWORD)bytes.size());
}
} // namespace TraySupport
