#pragma once
#include "../../plugins/Groups/TrayGuid.h"
// 自测直接使用正式实现，避免实验副本与生产逻辑分叉。
#include <objbase.h>
namespace GuidResearch {
using namespace TrayGuid;
inline bool FindLiveGuid(const Snapshot &snapshot, HWND owner, UINT id, const std::wstring &executable,
                  GUID &guid) {
    bool usesGuid = false;
    return FindLiveAddress(snapshot, owner, id, executable, guid, usesGuid) && usesGuid;
}
inline std::wstring Hex(HRESULT result) {
    wchar_t text[16];
    swprintf_s(text, L"0x%08lx", (unsigned long)result);
    return text;
}
inline std::wstring GuidText(const GUID &guid) {
    wchar_t text[40];
    StringFromGUID2(guid, text, 40);
    return text;
}
}
