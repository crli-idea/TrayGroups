#include "../common/AppVersion.h"
#include "../common/Win32.h"
#include "../common/tg/win32/Form.h"
#include "Application.h"

using namespace TraySupport;
using namespace Extensions;
const Manifest* Plugins::Find(const wstring& id) const {
    for (auto& item : modules)
        if (item.spec.id == id && item.spec.available)
            return &item.spec;
    return nullptr;
}
wstring Plugins::List(const Config::Node& profile, HWND resident) const {
    wstring out = L"[";
    for (auto& m : modules) {
        auto& spec = m.spec;
        if (out.size() > 1)
            out += L",";
        bool      configured = m.Requested(profile.Plugin(spec.id));
        DWORD_PTR live{};
        if (resident) {
            COPYDATASTRUCT request{StatusRequest, DWORD((spec.id.size() + 1) * sizeof(wchar_t)), (void*)spec.id.c_str()};
            if (!SendMessageTimeoutW(resident, WM_COPYDATA, 0, (LPARAM)&request, SMTO_ABORTIFHUNG | SMTO_BLOCK, 200, &live))
                resident = nullptr;
        }
        auto state = !spec.available ? L"missing" : live == 2 ? L"running" : live == 3 ? L"failed" : live == 1 ? L"disabled" : L"offline";
        out += L"{\"id\":" + Json(spec.id, true) + L",\"name\":" + Json(spec.title, true) + L",\"version\":" +
               (spec.available ? Json(spec.version, true) : L"null") + L",\"configured\":" + (configured ? L"true" : L"false") + L",\"enabled\":" +
               (spec.available && (live ? live == 2 : configured) ? L"true" : L"false") + L",\"state\":" + Json(state, true) + L",\"commands\":[";
        for (auto& action : spec.commands)
            out += Json(action.key, true) + L",";
        if (out.back() == L',')
            out.pop_back();
        out += L"]}";
    }
    return out + L"]";
}
bool Plugins::Switch(Application& app, const wstring& id, bool on) {
    auto m = Lookup(id);
    return m && Toggle(app, *m, on);
}
bool Plugins::Invoke(const wstring& id, const wstring& action) {
    auto item = Lookup(id);
    if (!item || editing || InCallback())
        return false;
    auto& m = *item;
    if (m.state != State::Running || std::ranges::find(m.spec.commands, action, &Action::key) == m.spec.commands.end())
        return false;
    Call guard(*this);
    return m.process ? m.Send(m.parent, action) : m.extension && m.extension->invoke && m.extension->invoke(action.c_str());
}
void Plugins::Changed(const wstring& id, const Config::Node& values) {
    auto item = Lookup(id);
    if (!item || item->state != State::Running)
        return;
    auto& m = *item;
    if (m.values == values)
        return;
    Call guard(*this);
    m.values = values;
    if (m.process) {
        if (!m.Send(m.parent, {}))
            m.Unload(true);
        return;
    }
    if (!m.extension || !m.extension->reload)
        return;
    auto fields = m.spec.Options(values);
    m.extension->reload(fields.data(), (UINT)fields.size());
}

namespace {
struct Page {
    Plugins&                                                  owner;
    const Manifest&                                           spec;
    wstring                                                   path;
    Config::Node                                              baseline, values;
    tg::win32::Form<Config::Node, Manifest::MaxFields, Field> form{spec.fields,
                                                                   {401, 402, 403, 404, 405, 406, 407},
                                                                   {411, 412, 413, 414, 415, 416, 417}};

    static INT_PTR CALLBACK Proc(HWND h, UINT msg, WPARAM w, LPARAM l) {
        if (msg == WM_INITDIALOG) {
            auto& page = *(Page*)l;
            SetWindowLongPtrW(h, DWLP_USER, l);
            SetWindowTextW(h, (page.spec.title + L" · " + page.spec.version).c_str());
            if (!page.form.Create(h, 10)) {
                EndDialog(h, -1);
                return TRUE;
            }
            // The resource reserves seven rows; collapse unused space in dialog units.
            RECT gap{0, 0, 0, int(Manifest::MaxFields - page.spec.fields.size()) * 22};
            MapDialogRect(h, &gap);
            for (auto id : {IDC_FORM_ERROR, IDOK, IDCANCEL}) {
                auto child = GetDlgItem(h, id);
                RECT r;
                GetWindowRect(child, &r);
                MapWindowPoints(nullptr, h, (POINT*)&r, 2);
                SetWindowPos(child, HWND_BOTTOM, r.left, r.top - gap.bottom, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
            }
            RECT r;
            GetWindowRect(h, &r);
            SetWindowPos(h, nullptr, r.left, r.top + gap.bottom / 2, r.right - r.left, r.bottom - r.top - gap.bottom, SWP_NOZORDER | SWP_NOACTIVATE);
            page.form.Load(h, page.values);
            return TRUE;
        }
        auto page = (Page*)GetWindowLongPtrW(h, DWLP_USER);
        if (!page)
            return FALSE;
        auto& form = page->form;
        if (msg == WM_HSCROLL)
            return form.Scroll(h, (HWND)l);
        if (msg != WM_COMMAND)
            return FALSE;
        if (w == IDCANCEL)
            return EndDialog(h, IDCANCEL);
        if (w == IDOK) {
            wstring error;
            auto    draft = page->values;
            if (auto id = form.Read(h, draft, error)) {
                SetFocus(GetDlgItem(h, id));
            } else if (draft == page->values || page->Save(draft, error))
                return EndDialog(h, IDOK);
            SetDlgItemTextW(h, IDC_FORM_ERROR, error.c_str());
            return TRUE;
        }
        if (form.Browse(h, w, GetModuleHandleW(nullptr), IDD_FOLDER))
            return TRUE;
        if (form.Changed(h, w))
            SetDlgItemTextW(h, IDC_FORM_ERROR, L"");
        return FALSE;
    }
    bool Save(const Config::Node& draft, wstring& error) {
        Config::Transaction tx(path);
        auto&               node = tx.root[L"plugins"][spec.id];
        for (auto& f : spec.fields)
            if (f.Get(values) != f.Get(draft))
                node.Set(f.key, f.Get(draft));
        if (!tx.Prepare(error, &baseline) || !tx.Commit(error))
            return false;
        owner.Changed(spec.id, draft);
        return true;
    }
};
} // namespace
void Plugins::Editor(Application& app, const Manifest& spec) {
    if (editing || InCallback())
        return;
    Page page{*this, spec, app.tray.profilePath};
    if (!Config::Read(page.path, page.baseline)) {
        MessageBoxW(app.window, L"无法读取插件配置，请检查 groups.yml。", spec.title.c_str(), MB_ICONERROR);
        return;
    }
    auto& source = page.baseline.Plugin(spec.id);
    for (auto& field : spec.fields)
        page.values.Set(field.key, field.Get(source));
    editing     = true;
    auto result = DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_PLUGIN_FORM), app.sheet.window ? app.sheet.window : app.window,
                                  Page::Proc, (LPARAM)&page);
    editing     = false;
    if (result == -1)
        app.LogError(L"插件设置窗口创建失败：" + spec.id);
}
