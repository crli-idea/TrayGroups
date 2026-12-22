#define NATIVE_TEST_BUILD
#include "../src/app/TrayGroups.cpp"
int WINAPI wWinMain(HINSTANCE,HINSTANCE,LPWSTR,int){
 app.root=L"C:\\work\\TrayGroups";app.recovery.path=app.root+L"\\restore-icons.tsv";
 app.RestoreHidden();return GetFileAttributesW(app.recovery.path.c_str())==INVALID_FILE_ATTRIBUTES?0:1;
}
