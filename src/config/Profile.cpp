#include "Profile.h"
#include "PortableIni.h"
#include "TrayConfig.h"
#define YAML_DECLARE_STATIC
#include <vector>
#include <yaml.h>

namespace Config {
using namespace TraySupport;
using std::wstring;
namespace {
// libyaml 校验语法并给出标量位置。只支持块映射和单行列表，拒绝重复键、标签及别名。
struct Span {
    size_t line, begin, end, indent;
};
struct Document {
    const wstring&              text;
    Node                        root;
    std::map<const Node*, Span> spans;
    std::vector<size_t>         lines;
    yaml_parser_t               parser{};
    yaml_event_t                event{};
    ~Document() {
        yaml_event_delete(&event);
        yaml_parser_delete(&parser);
    }
    yaml_event_type_t Next() {
        yaml_event_delete(&event);
        return yaml_parser_parse(&parser, &event) ? event.type : YAML_NO_EVENT;
    }
    size_t Offset(yaml_mark_t mark) const {
        size_t i = lines[mark.line];
        for (size_t n = 0; n < mark.column && i < text.size(); ++n) {
            if (IS_HIGH_SURROGATE(text[i]))
                ++i;
            ++i;
        }
        return i;
    }
    bool Scalar(wstring& out) const {
        auto& s = event.data.scalar;
        if (event.type != YAML_SCALAR_EVENT || s.anchor || s.tag || event.start_mark.line != event.end_mark.line)
            return false;
        out = Wide(std::string((const char*)s.value, s.length));
        return out.find_first_of(L"\n\r\0", 0, 3) == out.npos;
    }
    bool ParseNode(Node& node, size_t depth) {
        if (depth > 12 || spans.size() > 20000)
            return false;
        if (event.type == YAML_SCALAR_EVENT)
            return Scalar(node.value.emplace());
        node.sequence = event.type == YAML_SEQUENCE_START_EVENT;
        if (node.sequence ? event.data.sequence_start.anchor || event.data.sequence_start.tag
                          : event.type != YAML_MAPPING_START_EVENT || event.data.mapping_start.anchor || event.data.mapping_start.tag)
            return false;
        bool flow =
            node.sequence ? event.data.sequence_start.style == YAML_FLOW_SEQUENCE_STYLE : event.data.mapping_start.style == YAML_FLOW_MAPPING_STYLE;
        auto end = node.sequence ? YAML_SEQUENCE_END_EVENT : YAML_MAPPING_END_EVENT;
        while (Next() != end) {
            if (flow || event.type == YAML_NO_EVENT)
                return false;
            auto    mark = event.start_mark;
            wstring key;
            if (node.sequence) {
                if (event.type != YAML_SCALAR_EVENT)
                    return false;
                key = std::to_wstring(node.fields.size());
            } else {
                if (!Scalar(key) || key.empty() || key == L"<<" || !Next())
                    return false;
                key = Lower(key);
            }
            auto [it, inserted] = node.fields.try_emplace(key);
            if (!inserted || mark.line >= lines.size())
                return false;
            auto& child = it->second;
            auto& span  = spans[&child];
            span        = {lines[mark.line], Offset(event.start_mark), Offset(event.end_mark), mark.column};
            if (node.sequence) {
                auto dash = text.find(L'-', span.line);
                if (dash >= span.begin)
                    return false;
                span.indent = dash - span.line;
            }
            if (!ParseNode(child, depth + 1))
                return false;
            if (!child.value && child.fields.empty())
                span.end = Offset(event.end_mark);
        }
        return true;
    }
    bool Load() {
        if (!yaml_parser_initialize(&parser) || text.find_first_of(L"\x85\u2028\u2029") != text.npos)
            return false;
        lines.push_back(!text.empty() && text[0] == 0xfeff ? 1 : 0);
        for (size_t n = 0; n < text.size(); ++n) {
            if (text[n] == L'\r' && (n + 1 == text.size() || text[n + 1] != L'\n'))
                return false;
            if (text[n] == L'\n')
                lines.push_back(n + 1);
        }
        lines.push_back(text.size());
        auto bytes = Utf8(text);
        yaml_parser_set_input_string(&parser, (const unsigned char*)bytes.data(), bytes.size());
        if (Next() != YAML_STREAM_START_EVENT)
            return false;
        if (Next() == YAML_STREAM_END_EVENT)
            return true;
        return event.type == YAML_DOCUMENT_START_EVENT && event.data.document_start.implicit && Next() == YAML_MAPPING_START_EVENT &&
               event.data.mapping_start.style == YAML_BLOCK_MAPPING_STYLE && ParseNode(root, 0) && Next() == YAML_DOCUMENT_END_EVENT &&
               event.data.document_end.implicit && Next() == YAML_STREAM_END_EVENT;
    }
};
wstring Quote(const wstring& s) {
    wstring result = L"'";
    for (auto c : s) {
        if (c == L'\'')
            result += c;
        result += c;
    }
    return result + L"'";
}
wstring Literal(const Node& n) {
    if (!n.value)
        return n.sequence ? L"[]" : L"{}";
    auto& s = *n.value;
    return s == L"true" || s == L"false" || (!s.empty() && s.find_first_not_of(L"0123456789") == s.npos && (s.size() == 1 || s.front() != L'0'))
               ? s
               : Quote(s);
}

// 修改原文中的值，保留行尾注释、未改动行、缩进、BOM 和换行。
struct Writer {
    const Document& doc;
    wstring         nl = doc.text.find(L"\r\n") == wstring::npos ? L"\n" : L"\r\n";
    struct Edit {
        size_t  count{};
        wstring replacement;
    };
    std::map<size_t, Edit, std::greater<>> edits;
    wstring                                Row(const Node& parent, const wstring& key, const Node& n, size_t indent) {
        wstring result(indent, L' ');
        if (parent.sequence)
            result += L"-";
        else
            result += (key.find_first_not_of(L"abcdefghijklmnopqrstuvwxyz_") == key.npos ? key : Quote(key)) + L":";
        if (n.fields.empty())
            return result + L" " + Literal(n) + nl;
        return result + nl + Children(n, indent + 2);
    }
    wstring Children(const Node& n, size_t indent) {
        wstring result;
        size_t  index = 0;
        for (auto& [key, child] : n.fields)
            result += Row(n, key, n.sequence ? n.fields.at(std::to_wstring(index++)) : child, indent);
        return result;
    }
    bool Patch(const Node& old, const Node& next) {
        if (old == next)
            return true;
        const bool root = &old == &doc.root;
        auto       span = root ? Span{} : doc.spans.at(&old);
        if (old.value || next.value) {
            if (!old.value || !next.value)
                return false;
            edits[span.begin] = {span.end - span.begin, (span.begin == span.end ? L" " : L"") + Literal(next)};
            return true;
        }
        if (old.sequence != next.sequence)
            return false;
        size_t indent = root ? 0 : span.indent + 2;
        for (auto& [key, child] : old.fields) {
            auto location = doc.spans.at(&child);
            indent        = location.indent;
            if (next.fields.contains(key)) {
                if (!Patch(child, next.At(key)))
                    return false;
            } else {
                if (!child.value)
                    return false;
                edits[location.line] = {location.end - location.line, L""};
            }
        }
        size_t pos = root ? doc.text.size() : doc.text.find(L'\n', span.line);
        if (!root && next.fields.empty()) {
            auto colon = doc.text.find(L':', span.line + span.indent);
            if (colon >= pos)
                return false;
            edits[colon + 1] = {0, L" " + Literal(next)};
        }
        wstring added;
        size_t  index = 0;
        for (auto& [name, child] : next.fields) {
            auto key = next.sequence ? std::to_wstring(index++) : name;
            if (!old.fields.contains(key))
                added += Row(next, key, next.At(key), indent);
        }
        if (!added.empty()) {
            if (!root && old.fields.empty()) {
                size_t begin = span.begin;
                while (begin && doc.text[begin - 1] == L' ')
                    --begin;
                edits[begin] = {span.end - begin, L""};
            }
            if (old.sequence && !old.fields.empty())
                pos = doc.text.find(L'\n', doc.spans.at(&old.fields.at(std::to_wstring(old.fields.size() - 1))).line);
            if (!root && pos != wstring::npos)
                ++pos;
            else {
                pos = doc.text.size();
                if (pos && doc.text.back() != L'\n')
                    added = nl + added;
            }
            edits[pos].replacement.insert(0, added);
        }
        return true;
    }
    bool Render(const Node& next, wstring& text) {
        if (!Patch(doc.root, next))
            return false;
        text = doc.text;
        for (auto& [pos, edit] : edits)
            text.replace(pos, edit.count, edit.replacement);
        Node check;
        return Parse(text, check) && check == next;
    }
};
} // namespace
bool Parse(const wstring& text, Node& root) {
    Document doc{text};
    if (!doc.Load())
        return false;
    auto        mapping = [](const Node& n) { return !n.value && !n.sequence; };
    const auto& groups  = doc.root.Plugin(L"groups");
    if (!mapping(doc.root.At(L"host")) || !mapping(doc.root.At(L"plugins")) || (groups.fields.contains(L"order") && !groups.At(L"order").sequence))
        return false;
    for (auto& [id, plugin] : doc.root.At(L"plugins").fields) {
        if (!mapping(plugin))
            return false;
        if (plugin.fields.contains(L"enabled")) {
            auto flag = plugin.Get(L"enabled");
            if (flag != L"true" && flag != L"false" && flag != L"1" && flag != L"0")
                return false;
        }
    }
    for (auto key : {L"panel", L"programs", L"paths", L"icons"})
        if (!mapping(groups.At(key)))
            return false;
    root = std::move(doc.root);
    return true;
}
bool Read(const wstring& path, Node& root) {
    wstring text;
    return ReadText(path, text) && Parse(text, root);
}
Transaction::Transaction(const wstring& file) : path(file) {
    valid = ReadText(path, source) && Parse(source, root);
}
bool Transaction::Prepare(wstring& error, const Node* baseline) {
    Document original{source};
    if (!valid || !original.Load())
        return Fail(error, L"无法读取 groups.yml，请检查文件格式、缩进和重复键。");
    changed = original.root != root;
    if (!changed)
        return true;
    if (baseline) {
        for (auto& [key, plugin] : root.At(L"plugins").fields) {
            auto& before = original.root.Plugin(key);
            if (before != plugin && before != baseline->Plugin(key))
                return Fail(error, L"插件 " + key + L" 的配置已被修改，请重新加载后再试。");
        }
    }
    wstring result;
    if (!Writer{original}.Render(root, result))
        return Fail(error, L"配置结构不符合要求，未修改 groups.yml。");
    return PrepareText(pending, path, result) || Fail(error, L"无法写入配置草稿，请检查目录权限和文件大小。");
}
bool Transaction::Commit(wstring& error) {
    wstring current;
    if (!ReadText(path, current) || current != source)
        return Fail(error, L"groups.yml 已被修改，请重新加载后再试。");
    return !changed || pending.Commit(path) || Fail(error, L"无法替换 groups.yml，请检查文件权限。");
}

// 首次启动只导入一次。旧 INI 原样保留，已有 YAML 始终优先。
static void ImportInto(Node& root, const wstring& text) {
    static const std::map<wstring, wstring> names{{L"debuglogging", L"debug_logging"},
                                                  {L"foldoriginalicons", L"fold_original_icons"},
                                                  {L"iconmatch", L"icon_match"},
                                                  {L"iconsize", L"icon_size"},
                                                  {L"shownames", L"show_names"},
                                                  {L"showcapture", L"show_capture"},
                                                  {L"outputdirectory", L"output_directory"},
                                                  {L"filenameformat", L"file_name_format"},
                                                  {L"intervalminutes", L"interval_minutes"}};
    auto&                                   plugins = root[L"plugins"];
    auto&                                   groups  = plugins[L"groups"];
    auto&                                   wall    = plugins[L"wallpaper"];
    std::optional<wstring>                  sshfs;
    size_t                                  order = 0;
    for (PortableIni::Reader row{text}; row.Next();) {
        if (!row.Field() || row.section.empty())
            continue;
        auto  section = row.section.substr(1, row.section.size() - 2);
        auto& k       = row.key;
        auto& v       = row.value;
        if ((section == L"settings" && (k == L"debuglogging" || k == L"foldoriginalicons")) ||
            (section == L"panel" && (k == L"shownames" || k == L"showcapture")) || (section == L"sshfs" && k == L"enabled"))
            v = v == L"1" ? L"true" : L"false";
        auto key = names.contains(k) ? names.at(k) : k;
        if (section == L"plugins") {
            plugins[k].FlagTo(L"enabled", v == L"1");
            if (k == L"sshfs")
                sshfs = v;
        } else if (section == L"settings") {
            if (k != L"iconmatch" || std::ranges::find(TrayConfig::MatchModes, v) != std::end(TrayConfig::MatchModes))
                (k == L"debuglogging" ? root[L"host"] : groups).Set(key, v);
        } else if (section == L"grouporder") {
            auto& list = groups[L"order"];
            if (!order)
                list = {};
            list.sequence = true;
            list.Set(std::to_wstring(order++), v);
        } else if (section == L"panel")
            groups[L"panel"].Set(key, v);
        else if (section == L"programs" || section == L"icons" || section == L"paths")
            groups[section].Set(k, v);
        else if (section == L"window")
            root[L"host"][section].Set(k, v);
        else if (section == L"monitors" || section == L"byresolution")
            wall[section == L"monitors" ? section : L"by_resolution"].Set(k, v);
        else if (section == L"capture" || section == L"wallpaper" || section == L"sshfs")
            plugins[section].Set(key, v);
        else
            root[L"legacy"][section].Set(k, v);
    }
    if (sshfs)
        plugins[L"sshfs"].FlagTo(L"enabled", *sshfs == L"1");
}
Node Import(const wstring& ini) {
    Node result;
    ImportInto(result, ini);
    return result;
}
bool Migrate(const wstring& directory) {
    auto path = Path(directory);
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES)
        return true;
    wstring legacy, source;
    if (GetLastError() != ERROR_FILE_NOT_FOUND || !ReadText(directory + L"\\groups.ini", legacy))
        return false;
    if (auto resource = FindResourceW(nullptr, MAKEINTRESOURCEW(309), MAKEINTRESOURCEW(10))) {
        auto bytes = static_cast<const char*>(LockResource(LoadResource(nullptr, resource)));
        if (!bytes)
            return false;
        source = Wide(std::string(bytes, SizeofResource(nullptr, resource)));
    }
    Document defaults{source};
    if (!defaults.Load())
        return false;
    auto next = defaults.root;
    if (!legacy.empty())
        ImportInto(next, legacy);
    wstring     output;
    PendingFile file;
    return Writer{defaults}.Render(next, output) && PrepareText(file, path, output) && file.Commit(path, false);
}
} // namespace Config
