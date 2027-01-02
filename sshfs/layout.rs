#[cfg(windows)]
use dialog_layout::{
    column, row, spacer,
    win32::{Widget::*, *},
};
#[cfg(windows)]
pub fn compile() -> Result<(), dialog_layout::Error> {
    let title = row(
        5,
        [
            label(0, "已保存的 SSHFS 密钥映射").grow(),
            button(14, "立即检测").width(60),
            button(15, "重连所选").width(60),
        ],
    );
    let timing = row(
        5,
        [
            widget(CheckBox, 10, "自动恢复").width(65),
            label(0, "每").width(12),
            field(Number, 11).width(36),
            label(0, "秒检测，连续失败").width(91),
            field(Number, 12).width(30),
            label(0, "次后重试").grow(),
        ],
    );
    let buttons = row(
        5,
        [
            spacer(),
            widget(DefaultButton, 1, "保存").width(52),
            button(2, "关闭").width(52),
        ],
    );
    let body = column(
        6,
        [
            title,
            field(List, 20).height(74).grow(),
            label(21, ""),
            timing,
            label(22, "只恢复原映射，不强制断开使用中的网络盘。"),
            buttons,
        ],
    );
    Dialog::new(101, "SSHFS 网络盘 · TrayGroups", 372)
        .font("Microsoft YaHei UI", 9)
        .minimize()
        .compile_app(body.padding(9))
}

#[cfg(not(windows))]
pub fn compile() -> Result<(), ()> {
    Ok(())
}
