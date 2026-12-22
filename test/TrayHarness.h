#pragma once
// Tests provide the entry point and replace the encoder with a local fixture.
#ifndef NATIVE_TEST_BUILD
#define NATIVE_TEST_BUILD
#endif
#include "../src/app/TrayGroups.cpp"
#include "../src/explorer/Toolbar.h"
#include "../src/explorer/TrayAccess.h"
using namespace Explorer;
using TrayPanel::CallbackSequence;
#include "../src/capture/ScreenCaptureTimer.cpp"
