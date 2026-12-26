// Standalone plugin consumer: no host, YAML library or desktop session.
#include <tg/Form.h>
#include <tg/Layout.h>
#include <tg/Unique.h>
#include <cassert>
#include <cstdio>
#include <type_traits>
#ifdef _WIN32
#include <tg/win32/Controls.h>
#include <tg/win32/NativeHandles.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif

static int closed = 0;
static void Close(int id) {
    assert(id == closed++);
}

int main() {
    struct Options {
        unsigned minutes = 10;
        bool enabled = false;
        std::wstring name;
    } draft;
    static constexpr const wchar_t* presets[]{L"one", L"two"};
    constexpr tg::ui::Field<Options> fields[]{
        {L"minutes", L"Interval", &Options::minutes, {1, 1440}, L"", 0, {tg::ui::Control::Slider, L"Timer"}},
        {L"enabled", L"Enabled", &Options::enabled},
        {L"name", L"Name", &Options::name, {}, L"", 6, {tg::ui::Control::Presets, L"Output", presets, L"capture"}},
    };
    static_assert(fields[2].view.presets.size() == 2);
    for (auto input : {L"", L"0", L"-1", L" 1", L"3x", L"1441", L"9999999999999999999999999"})
        assert(!fields[0].Set(draft, input) && draft.minutes == 10);
    assert(fields[0].Set(draft, L"1440") && fields[0].Get(draft) == L"1440");
    assert(fields[1].Set(draft, L"true") && !fields[1].Set(draft, L"off") && draft.enabled);
    assert(fields[2].Set(draft, L"中文") && !fields[2].Set(draft, L"abc\ndef") && !fields[2].Set(draft, L"1234567"));
    assert(fields[2].Get(draft) == L"中文");
    puts("PASS portable fields: bounds, booleans, Unicode and rejected input preserve the draft");
    using Resource = tg::Unique<int, Close, -1>;
    static_assert(!std::is_copy_constructible_v<Resource>);
    {
        Resource first(0), second(1);
        first = std::move(second);
        assert(first && !second && closed == 1);
        first.Reset(1);
        assert(closed == 1);
        Resource last(first.Release());
        assert(!first && last);
    }
    assert(closed == 2);

    constexpr tg::ui::Scale px{144};
    static_assert(px(11) == 17 && px(-11) == -17);
    constexpr tg::ui::Rect left{-1920, -200, 0, 840};
    constexpr auto panel = tg::ui::FitToWorkArea(left, -100, 790, px(420), px(200));
    static_assert(panel.left == -630 && panel.top == 540 && panel.right == 0 && panel.bottom == 840);
    constexpr auto large = tg::ui::FitToWorkArea(left, 800, 900, 2400, 1440);
    static_assert(large.left == left.left && large.top == left.top);
#ifdef _WIN32
    assert(!NativeHandles::Handle{} && !NativeHandles::Handle(INVALID_HANDLE_VALUE));
    for (unsigned dpi : {96, 120, 144, 192})
        for (int i = -600; i <= 600; ++i)
            assert(tg::ui::Scale{dpi}(i) == MulDiv(i, dpi, 96));
    auto box = tg::win32::FitToWorkArea({-1920, -200, 0, 840}, -100, 790, px(420), px(200));
    assert(box.left == panel.left && box.top == panel.top);
#else
    using File = tg::Unique<int, close, -1>;
    int fd = open("/dev/null", O_RDONLY);
    {
        File file(fd);
        assert(file);
    }
    assert(fcntl(fd, F_GETFD) == -1 && errno == EBADF);
#endif
    puts("PASS standalone toolkit: resource lifetime, DPI and multi-monitor layout");
}
