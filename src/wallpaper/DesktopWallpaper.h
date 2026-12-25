#pragma once
#include "../config/Node.h"
#include <algorithm>
#include <functional>
#include <windows.h>

#include <optional>
#include <shobjidl.h>
#include <string>
#include <vector>
// 按需访问 Windows 壁纸服务；不创建常驻窗口、线程或图片缓存。
namespace Wallpaper {
struct Monitor {
    std::wstring devicePath, name, manufacturer, product, serial, identity, image;
    RECT         rect    = {};
    bool         primary = false, connected = false, portableIdentity = false;
};
struct Snapshot {
    std::vector<Monitor>       monitors;
    DESKTOP_WALLPAPER_POSITION position  = DWPOS_FILL;
    bool                       slideshow = false;
};
struct Change {
    Monitor      monitor;
    std::wstring image;
};
// 未编辑的屏幕直接显示系统当前值。空字符串是待校验的输入，不能等同于未编辑。
// 只借用本插件草稿。宿主执行暂存与提交，失败时由壁纸服务撤销系统改动。
struct Save {
    Config::Node&         options;
    std::function<bool()> prepare, commit;
};
struct Draft {
    struct Row {
        Monitor                     monitor;
        std::optional<std::wstring> edit;
        const std::wstring&         Image() const { return edit ? *edit : monitor.image; }
    };
    std::vector<Row>                          rows;
    std::optional<DESKTOP_WALLPAPER_POSITION> position;
    bool                                      Edited() const {
        return position.has_value() || std::any_of(rows.begin(), rows.end(), [](const Row& row) { return row.edit.has_value(); });
    }
    bool Refresh(std::vector<Monitor> monitors);
    bool Apply(const std::wstring& directory, std::wstring& error, Save* update = nullptr);
};
HBITMAP Thumbnail(const std::wstring& path, SIZE size);
bool    Read(Snapshot& snapshot, std::wstring& error);
// 在调用系统前重新验证设备路径、硬件身份和图片；不以显示编号重新绑定。
bool         Apply(const std::vector<Change>& changes, DESKTOP_WALLPAPER_POSITION position, bool changePosition, std::wstring& error,
                   const std::wstring& saveDirectory = L"", Save* update = nullptr);
bool         Reapply(const std::wstring& directory, std::wstring& error, const Config::Node& options);
std::wstring Label(const Monitor& monitor);
// defaults/groups.yml 打包为程序旁 groups.yml；相对路径以程序目录为基准。
std::wstring DefaultImage(const std::wstring& directory, int width, int height, const Config::Node& options);
// EDID 与重复序列号处理独立于设备 API，方便对多屏/无序列号情况回归。
bool DecodeEdid(const std::vector<unsigned char>& bytes, Monitor& monitor);
void AssignIdentities(std::vector<Monitor>& monitors);
#ifdef NATIVE_TEST_BUILD
struct TestHooks {
    bool (*read)(Snapshot&, std::wstring&)                            = nullptr;
    HRESULT (*setWallpaper)(const std::wstring&, const std::wstring&) = nullptr;
    HRESULT (*setPosition)(DESKTOP_WALLPAPER_POSITION)                = nullptr;
};
extern TestHooks testHooks;
#endif
} // namespace Wallpaper
