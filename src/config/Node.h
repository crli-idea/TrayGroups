#pragma once
#include <map>
#include <optional>
#include <string>

// 插件只接收自己的子树。文件路径、解析器和提交操作只在宿主中使用。
namespace Config {
struct Node {
    using Key = std::wstring;
    std::map<Key, Node> fields;
    std::optional<Key>  value;
    bool                sequence                      = false;
    bool                operator==(const Node&) const = default;
    Node&               operator[](const Key& key) { return fields[key]; }
    const Node&         At(const Key& key) const {
        static const Node empty;
        auto              it = fields.find(key);
        return it == fields.end() ? empty : it->second;
    }
    const Node& Plugin(const Key& name) const { return At(L"plugins").At(name); }
    Key         Get(const Key& key, const Key& fallback = {}) const { return At(key).value.value_or(fallback); }
    bool        Flag(const Key& key, bool fallback = false) const {
        auto s = Get(key);
        return s == L"true" || s == L"1" || (fallback && s != L"false" && s != L"0");
    }
    void Set(const Key& key, Key text) { fields[key] = Node{{}, std::move(text)}; }
    void FlagTo(const Key& key, bool on) { Set(key, on ? L"true" : L"false"); }
};
} // namespace Config
