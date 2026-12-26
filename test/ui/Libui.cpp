#include "Case.h"
#include <ui.h>

START {
    uiInitOptions o{};
    auto          error = uiInit(&o);
    if (error) {
        puts(error);
        uiFreeInitError(error);
        return false;
    }
    return true;
}
STOP {
    uiUninit();
}
struct Page {
    Trial*    t;
    uiWindow* win      = uiNewWindow("定时截图", 380, 205, 0);
    uiEntry * interval = uiNewEntry(), *folder = uiNewEntry(), *format = uiNewEntry();
    uiLabel*  status = uiNewLabel("");
    bool      Read(bool check) {
        char *a = uiEntryText(interval), *b = uiEntryText(folder), *c = uiEntryText(format);
        bool  result = check ? t->Initial(a, b, c) : t->Save(a, b, c);
        uiFreeText(a);
        uiFreeText(b);
        uiFreeText(c);
        return result;
    }
    static void Save(uiButton*, void* data) {
        auto p = static_cast<Page*>(data);
        if (p->Read(false))
            uiQuit();
        else
            uiLabelSetText(p->status, "间隔须为 1–1440 分钟，其他项不能为空");
    }
};
SHOW {
    Page p{t};
    uiWindowSetMargined(p.win, 1);
    uiForm* form = uiNewForm();
    uiFormSetPadded(form, 1);
    uiWindowSetChild(p.win, uiControl(form));
    uiEntrySetText(p.interval, t->values.interval);
    uiEntrySetText(p.folder, t->values.folder);
    uiEntrySetText(p.format, t->values.format);
    uiFormAppend(form, "截图间隔（分钟）", uiControl(p.interval), 0);
    uiFormAppend(form, "保存目录", uiControl(p.folder), 0);
    uiFormAppend(form, "文件名格式", uiControl(p.format), 0);
    uiFormAppend(form, "", uiControl(p.status), 1);
    auto buttons = uiNewHorizontalBox();
    uiBoxSetPadded(buttons, 1);
    auto save = uiNewButton("保存"), cancel = uiNewButton("取消");
    uiBoxAppend(buttons, uiControl(save), 1);
    uiBoxAppend(buttons, uiControl(cancel), 1);
    uiFormAppend(form, "", uiControl(buttons), 0);
    uiButtonOnClicked(save, Page::Save, &p);
    uiButtonOnClicked(cancel, [](uiButton*, void*) { uiQuit(); }, nullptr);
    uiWindowOnClosing(
        p.win,
        [](uiWindow*, void*) {
            uiQuit();
            return 0;
        },
        nullptr);
    uiControlShow(uiControl(p.win));
    if (t->action)
        uiTimer(
            500,
            [](void* data) {
                auto p = static_cast<Page*>(data);
                p->t->opened();
                p->t->initialized = p->Read(true);
                uiEntrySetText(p->interval, p->t->action == 1 ? "25" : "50");
                uiEntrySetText(p->folder, "D:\\测试");
                uiEntrySetText(p->format, "HH-mm-ss");
                if (p->t->action == 1)
                    Page::Save(nullptr, p);
                else
                    uiQuit();
                return 0;
            },
            &p);
    uiMain();
    uiControlDestroy(uiControl(p.win));
}
