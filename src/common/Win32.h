#pragma once
// 所有窗口实现共用 Unicode、目标 Windows 版本和原生控件声明。
#ifndef UNICODE
#define UNICODE
#endif
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00
#include <windows.h>

#include <algorithm>
#include <commctrl.h>
#include <shellapi.h>
#include <string>
#include <vector>
