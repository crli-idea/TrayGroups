#include "Case.h"
#include <wx/wx.h>
class App : public wxApp {
  public:
    bool OnInit() override {
        SetExitOnFrameDelete(false);
        return true;
    }
};
wxIMPLEMENT_APP_NO_MAIN(App);
START {
    int argc = 0;
    return wxEntryStart(argc, static_cast<wxChar**>(nullptr)) && wxTheApp->CallOnInit();
}
STOP {
    wxTheApp->OnExit();
    wxEntryCleanup();
}
SHOW {
    wxDialog d(nullptr, wxID_ANY, L"定时截图");
    auto     layout = new wxBoxSizer(wxVERTICAL);
    auto     grid   = new wxFlexGridSizer(2, d.FromDIP(14), d.FromDIP(14));
    grid->AddGrowableCol(1);
    auto edit = [&](const wchar_t* label, const char* v) {
        grid->Add(new wxStaticText(&d, wxID_ANY, label), 0, wxALIGN_CENTER_VERTICAL);
        auto e = new wxTextCtrl(&d, wxID_ANY, wxString::FromUTF8(v), wxDefaultPosition, d.FromDIP(wxSize(210, -1)));
        grid->Add(e, 1, wxEXPAND);
        return e;
    };
    auto a       = edit(L"截图间隔（分钟）", t->values.interval);
    auto b       = edit(L"保存目录", t->values.folder);
    auto c       = edit(L"文件名格式", t->values.format);
    auto status  = new wxStaticText(&d, wxID_ANY, "");
    auto buttons = new wxBoxSizer(wxHORIZONTAL);
    auto save    = new wxButton(&d, wxID_OK, L"保存");
    buttons->Add(save, 0, wxRIGHT, d.FromDIP(8));
    buttons->Add(new wxButton(&d, wxID_CANCEL, L"取消"));
    layout->Add(grid, 1, wxALL | wxEXPAND, d.FromDIP(18));
    layout->Add(status, 0, wxLEFT, d.FromDIP(18));
    layout->Add(buttons, 0, wxALL | wxALIGN_RIGHT, d.FromDIP(18));
    d.SetSizerAndFit(layout);
    d.Bind(
        wxEVT_BUTTON,
        [&](wxCommandEvent&) {
            if (t->Save(a->GetValue().utf8_str(), b->GetValue().utf8_str(), c->GetValue().utf8_str()))
                d.EndModal(wxID_OK);
            else
                status->SetLabel(L"间隔须为 1–1440 分钟，其他项不能为空");
        },
        wxID_OK);
    wxTimer timer(&d);
    d.Bind(wxEVT_TIMER, [&](wxTimerEvent&) {
        t->opened();
        t->initialized = t->Initial(a->GetValue().utf8_str(), b->GetValue().utf8_str(), c->GetValue().utf8_str());
        a->SetValue(t->action == 1 ? "25" : "50");
        b->SetValue(L"D:\\测试");
        c->SetValue("HH-mm-ss");
        wxCommandEvent cmd(wxEVT_BUTTON, t->action == 1 ? wxID_OK : wxID_CANCEL);
        d.ProcessWindowEvent(cmd);
    });
    if (t->action)
        timer.StartOnce(500);
    d.ShowModal();
}
