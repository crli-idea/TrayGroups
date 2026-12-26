#include "Case.h"
#include "Settings.h"

START {
    return true;
}
STOP {}

SHOW {
    auto view = Settings::create();
    view->set_minutes(t->values.interval);
    view->set_folder(t->values.folder);
    view->set_pattern(t->values.format);
    view->on_save([&] {
        if (t->Save(view->get_minutes().data(), view->get_folder().data(), view->get_pattern().data()))
            view->hide();
        else
            view->set_error("间隔须为 1–1440 分钟，其他项不能为空");
    });
    view->on_cancel([&] { view->hide(); });
    view->show();
    if (t->action)
        slint::Timer::single_shot(std::chrono::milliseconds(500), [&] {
            t->opened();
            t->initialized = t->Initial(view->get_minutes().data(), view->get_folder().data(), view->get_pattern().data());
            if (getenv("UI_PHOTO")) {
                if (auto pic = view->window().take_snapshot()) {
                    auto f = fopen("client.rgba", "wb");
                    fprintf(f, "%u %u\n", pic->width(), pic->height());
                    fwrite(pic->begin(), 4, pic->width() * pic->height(), f);
                    fclose(f);
                }
            }
            view->set_minutes(t->action == 1 ? "25" : "50");
            view->set_folder("D:\\测试");
            view->set_pattern("HH-mm-ss");
            if (t->action == 1)
                view->invoke_save();
            else
                view->invoke_cancel();
        });
    slint::run_event_loop();
}
