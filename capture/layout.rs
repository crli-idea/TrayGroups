#[cfg(windows)]
use dialog_layout::{
    column, row, spacer,
    win32::{Widget::*, *},
};
#[cfg(windows)]
fn main() -> Result<(), dialog_layout::Error> {
    let timing = row(
        5,
        [
            widget(CheckBox, 10, "启用定时截图").width(90),
            label(0, "每").width(12),
            field(Number, 11).width(36),
            label(0, "分钟").width(25),
            field(Right, 20).grow(),
        ],
    );
    let name = row(
        5,
        [
            field(TextBox, 13).grow(),
            label(0, ".png").width(26),
            widget(Right, 0, "HH 时   mm 分   ss 秒").width(110),
        ],
    );
    let file = group(
        0,
        "保存",
        column(
            4,
            [
                form(45, [("保存目录", field(TextBox, 12)), ("文件名", name)]),
                label(21, ""),
                label(0, "所有显示器合并为一张图片，按天保存。锁屏时跳过。"),
            ],
        ),
    );
    let buttons = row(
        5,
        [
            button(14, "立即截图").width(60),
            button(15, "打开目录").width(60),
            spacer(),
            widget(DefaultButton, 1, "保存").width(52),
            button(2, "关闭").width(52),
        ],
    );
    let body = column(7, [timing, file, field(Paragraph, 22).height(20).grow(), buttons]);
    Dialog::new(101, "定时截图 · TrayGroups", 370)
        .font("Microsoft YaHei UI", 9)
        .minimize()
        .compile_app(body.padding(9))
}

#[cfg(not(windows))]
fn main() {}
