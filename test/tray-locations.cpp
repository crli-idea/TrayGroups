
#include "TrayHarness.h"

#include "TestFiles.h"
int WINAPI wWinMain(HINSTANCE,HINSTANCE,LPWSTR,int){
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto all=Explorer::ReadLocations(app.recovery.records);std::wstring report;
    for(const auto& item:all){
        RECT toolbar={};GetWindowRect(item.toolbar,&toolbar);
        report+=item.process+L"\t"+Escape(FriendlyIconName(item))+L"\towner="+std::to_wstring((ULONG_PTR)item.owner)+L"\tid="+std::to_wstring(item.id)+L"\ttoolbar="+std::to_wstring((ULONG_PTR)item.toolbar)+L"\tparent="+ClassOf(GetParent(item.toolbar))+L"\thidden="+std::to_wstring((item.state&TBSTATE_HIDDEN)!=0)+L"\tcommand="+std::to_wstring(item.command)+L"\tleft="+std::to_wstring(toolbar.left)+L"\ttop="+std::to_wstring(toolbar.top)+L"\n";
    }
    all.clear();std::wstring exe=ExePath();exe.resize(exe.find_last_of(L'\\'));WriteText(exe+L"\\tray-locations.tsv",report);return 0;
}
