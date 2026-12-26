#pragma once
#include <cstdlib>
#include <cstring>

// 插件的字段定义与校验：不引用窗口、YAML、文件或宿主。
struct Values {
    char interval[16] = "10", folder[512] = "Captures", format[80] = "HH-mm";
};
struct Field {
    const wchar_t *key, *label;
    int            min = 0, max = 0;
};
inline constexpr Field fields[] = {
    {L"interval_minutes", L"截图间隔（分钟）", 1, 1440},
    {L"output_directory", L"保存目录"},
    {L"file_name_format", L"文件名格式"},
};
inline const Field* InvalidField(const char* minutes, const char* path, const char* name) {
    if (!*minutes || strlen(minutes) > 4 || strspn(minutes, "0123456789") != strlen(minutes) || atoi(minutes) < fields[0].min ||
        atoi(minutes) > fields[0].max)
        return &fields[0];
    if (!*path || strlen(path) >= sizeof(Values::folder) || strpbrk(path, "\r\n"))
        return &fields[1];
    if (!*name || strlen(name) >= sizeof(Values::format) || strpbrk(name, "\r\n"))
        return &fields[2];
    return nullptr;
}
