#include "TrayHarness.h"

#include "TestFiles.h"
int WINAPI wWinMain(HINSTANCE,HINSTANCE,LPWSTR,int) {
 auto current=app.ReadTray();std::wstring report;
 for(const auto& i:current) report+=i.process+L"\t"+i.tip+L"\tclass="+ClassOf(i.owner)+L"\tcallback="+std::to_wstring(i.callback)+L"\tid="+std::to_wstring(i.id)+L"\ttoolbar="+std::to_wstring((ULONG_PTR)i.toolbar)+L"\tparent="+ClassOf(GetParent(i.toolbar))+L"\tcommand="+std::to_wstring(i.command)+L"\thidden="+std::to_wstring((i.state&TBSTATE_HIDDEN)!=0)+L"\tgroup="+i.group+L"\tkey="+i.key+L"\n";
 std::wstring path=ExePath();path.resize(path.find_last_of(L'\\'));WriteText(path+L"\\inventory.tsv",report);current.clear();return 0;
}
