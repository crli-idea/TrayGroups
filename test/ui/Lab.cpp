#define UI_HOST
#include "../../src/config/Profile.h"
#include "Case.h"
#include <algorithm>
#include <array>
#include <set>

using namespace TraySupport;
using std::wstring;
using Data = std::array<std::string, std::size(fields)>;

static std::string Quote(const wstring& s) {
    return Utf8(Json(s, true));
}
static int Error(int code, const wstring& key) {
    fprintf(stderr, "{\"code\":%d,\"error\":%s}\n", code, Quote(key).c_str());
    return code;
}
static int ShowEditor(const wstring& root, Data& draft, int action) {
    if (action) {
        auto desktop = CreateDesktopW((L"Demo" + std::to_wstring(GetCurrentProcessId())).c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
        if (!desktop || !SetThreadDesktop(desktop))
            return Error(3, L"desktop");
    }
    NativeHandles::Unique<HMODULE, FreeLibrary> dll(
        LoadLibraryExW((root + L"\\Form\\sample.dll").c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32));
    if (!dll)
        return Error(3, L"form unavailable");
    auto        query = (TG_QueryPlugin)GetProcAddress(dll, "TrayGroupsPluginV3");
    auto        show  = (Show)GetProcAddress(dll, "ShowSettings");
    const auto* api   = query ? query() : nullptr;
    Trial       t{{}, [] {}, action};
#ifdef LAB_TEST
    if (getenv("LAB_SYNC"))
        t.opened = [] {
            puts("ready");
            fflush(stdout);
            getchar();
        };
#endif
    if (!t.Save(draft[0].c_str(), draft[1].c_str(), draft[2].c_str()))
        return Error(2, L"invalid draft");
    t.saved = false;
    TG_HostV3 host{sizeof host, TG_ABI_V3};
    if (!show || !api || api->abi != TG_ABI_V3 || !api->start(&host,nullptr,0))
        return Error(3, L"form start");
    show(&t);
    api->stop();
    if (action && !t.initialized)
        return Error(3, L"initial fields");
    if (!t.saved)
        return 1;
    draft = {t.values.interval, t.values.folder, t.values.format};
    return 0;
}

int wmain(int argc, wchar_t** argv) {
    const wstring verb = argc > 1 ? argv[1] : L"help";
    if (verb == L"help" || verb == L"--help") {
        puts("CaptureLab show | schema | edit | set [--dry-run] key=value ...");
        return 0;
    }
    if (verb == L"schema" && argc == 2) {
        std::string result = "[";
        for (auto& f : fields) {
            if (result.size() > 1)
                result += ",";
            result += "{\"key\":" + Quote(f.key) + ",\"label\":" + Quote(f.label);
            if (f.max)
                result += ",\"min\":" + std::to_string(f.min) + ",\"max\":" + std::to_string(f.max);
            result += "}";
        }
        puts((result + "]").c_str());
        return 0;
    }
    bool gui = verb == L"edit", write = verb == L"set";
    if (!write && ((!gui && verb != L"show") || argc != 2))
        return Error(2, L"usage");
    const auto   exe = ExePath(), root = exe.substr(0, exe.find_last_of(L'\\'));
    const auto   file = root + L"\\capture-demo.yml";
    Config::Node baseline;
    if (!Config::Read(file, baseline))
        return Error(3, L"invalid YAML");
    auto&  plugin = baseline.Plugin(L"capture");
    Values defaults;
    Data   draft{defaults.interval, defaults.folder, defaults.format};
    for (size_t i = 0; i < draft.size(); ++i)
        draft[i] = Utf8(plugin.Get(fields[i].key, Wide(draft[i])));
    auto              before = draft;
    bool              dry    = false;
    std::set<wstring> keys;
    for (int n = 2; n < argc; ++n) {
        wstring arg = argv[n];
        if (arg == L"--dry-run" && !dry) {
            dry = true;
            continue;
        }
        auto pos = arg.find(L'=');
        auto key = arg.substr(0, pos);
        auto f   = std::find_if(std::begin(fields), std::end(fields), [&](auto& field) { return key == field.key; });
        if (pos == wstring::npos || f == std::end(fields) || !keys.insert(key).second)
            return Error(2, key);
        draft[f - fields] = Utf8(arg.substr(pos + 1));
    }
    if (write && keys.empty())
        return Error(2, L"empty patch");
    if (gui) {
        int action = 0;
#ifdef LAB_TEST
        if (auto test = getenv("LAB_ACTION"))
            action = atoi(test);
#endif
        int result = ShowEditor(root, draft, action);
        if (result == 1) {
            puts("{\"cancelled\":true}");
            return 0;
        }
        if (result)
            return result;
    }
    if (auto f = InvalidField(draft[0].c_str(), draft[1].c_str(), draft[2].c_str()))
        return Error(2, f->key);
    bool changed = draft != before;
    if (changed && !dry) {
        Config::Transaction tx(file);
        for (size_t i = 0; i < draft.size(); ++i)
            if (draft[i] != before[i])
                tx.root[L"plugins"][L"capture"].Set(fields[i].key, Wide(draft[i]));
        wstring error;
        if (!tx.Prepare(error, &baseline) || !tx.Commit(error))
            return Error(4, error);
    }
    std::string json = std::string("{\"saved\":") + (changed && !dry ? "true" : "false");
    for (size_t i = 0; i < draft.size(); ++i)
        json += "," + Quote(fields[i].key) + ":" + Quote(Wide(draft[i]));
    puts((json + "}").c_str());
    return 0;
}
