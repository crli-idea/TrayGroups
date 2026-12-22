#include "TrayHarness.h"

#include "TestFiles.h"

// Read-only snapshot. Does not change icon state or send application callbacks.
int WINAPI wWinMain(HINSTANCE,HINSTANCE,LPWSTR,int){
    auto icons=Explorer::ReadLocations(app.tray.recovery.records);unsigned hiddenCount=0;std::wstring report;
    HWND host=FindWindowW(Update::HostClass,nullptr);DWORD hostPid=0;if(host)GetWindowThreadProcessId(host,&hostPid);
    report=L"host="+std::to_wstring((ULONG_PTR)host)+L" pid="+std::to_wstring(hostPid)+L"\n";
    for(const auto& item:icons){
        bool hidden=(item.state&TBSTATE_HIDDEN)!=0;hiddenCount+=hidden;
        report+=item.process+L"\t"+Escape(item.tip)+L"\tclass="+StableClass(item.ownerClass)+
            L"\tpid="+std::to_wstring(item.runtime.pid)+L"\tstarted="+std::to_wstring(item.runtime.started)+
            L"\towner="+std::to_wstring((ULONG_PTR)item.owner)+L"\tid="+std::to_wstring(item.id)+
            L"\ttoolbar="+std::to_wstring((ULONG_PTR)item.toolbar)+L"\tparent="+ClassOf(GetParent(item.toolbar))+
            L"\thidden="+std::to_wstring(hidden)+L"\tguid="+(item.usesGuid?GuidKey(item.guid):L"none")+L"\n";
    }
    report+=L"entries="+std::to_wstring(icons.size())+L" hidden="+std::to_wstring(hiddenCount)+L"\n";
    icons.clear();std::wstring output=ExePath();output.resize(output.find_last_of(L'\\'));
    return WriteText(output+L"\\recovery-diagnostics.txt",report)?0:1;
}
