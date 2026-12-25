#pragma once
// Tests provide the entry point and replace the encoder with a local fixture.
#ifndef NATIVE_TEST_BUILD
#define NATIVE_TEST_BUILD
#endif
#include "../src/common/Win32.h"
#include "../src/app/Application.h"
#include "../src/common/AppVersion.h"
#include "../src/common/DebugLog.h"
#include "../src/common/NativeResources.h"
#include "../src/ui/WallpaperPage.h"
#include "../plugins/Groups/TrayInspector.h"
#include "../plugins/Groups/TrayList.h"
#include "../src/update/UpdateHost.h"
#include <windowsx.h>
#include <wtsapi32.h>
using namespace TraySupport;
using namespace TrayIdentity;
using TrayPanel::FriendlyIconName;
static Application app;
static std::wstring ControlText(HWND control){return Trim(WindowText(control));}
#include "../plugins/Groups/Toolbar.h"
#include "../plugins/Groups/TrayAccess.h"
using namespace Explorer;
using TrayPanel::CallbackSequence;
#include "../src/capture/ScreenCaptureTimer.cpp"
