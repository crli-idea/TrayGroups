#pragma once
#include <cwchar>
#include <span>
#include <string>
#include <variant>

// 表单只描述数据。窗口和 CLI 使用相同的键、范围和转换规则；不持有草稿或插件指针。
namespace tg::ui {
struct Range {
    int min, max;
};
enum class Control { Auto, Slider, Folder, Presets };
struct Presentation {
    Control                         control = Control::Auto;
    const wchar_t*                  group   = L"";
    std::span<const wchar_t* const> presets{};
    const wchar_t*                  requiresFeature = L"";
};
template <class T> struct Field {
    using Member = std::variant<int T::*, unsigned T::*, bool T::*, std::wstring T::*>;

    const wchar_t *key, *label;
    Member         member;
    Range          range{};
    const wchar_t* hint  = L"";
    unsigned       limit = 0;
    Presentation   view{};
    bool           Flag() const { return std::holds_alternative<bool T::*>(member); }
    bool           Text() const { return std::holds_alternative<std::wstring T::*>(member); }
    std::wstring   Get(const T& model) const {
        if (Flag())
            return model.*std::get<bool T::*>(member) ? L"true" : L"false";
        if (Text())
            return model.*std::get<std::wstring T::*>(member);
        if (auto p = std::get_if<int T::*>(&member))
            return std::to_wstring(model.*(*p));
        return std::to_wstring(model.*std::get<unsigned T::*>(member));
    }
    bool Set(T& draft, const std::wstring& value) const {
        if (Flag()) {
            if (value != L"true" && value != L"false")
                return false;
            draft.*std::get<bool T::*>(member) = value == L"true";
        } else if (Text()) {
            if (value.empty() || (limit && value.size() > limit) || value.find_first_of(L"\r\n") != value.npos)
                return false;
            draft.*std::get<std::wstring T::*>(member) = value;
        } else {
            if (value.empty() || value.find_first_not_of(L"0123456789") != value.npos)
                return false;
            unsigned long number = std::wcstoul(value.c_str(), nullptr, 10);
            if (number < (unsigned)range.min || number > (unsigned)range.max)
                return false;
            if (auto p = std::get_if<int T::*>(&member))
                draft.*(*p) = (int)number;
            else
                draft.*std::get<unsigned T::*>(member) = (unsigned)number;
        }
        return true;
    }
    std::wstring Hint() const {
        if (Text() || Flag())
            return hint;
        return std::to_wstring(range.min) + L"–" + std::to_wstring(range.max) + L" " + hint;
    }
};
} // namespace tg::ui
