#[cfg(windows)]
use dialog_layout::{
    column, row, spacer,
    win32::{Widget::*, *},
};
#[cfg(windows)]
fn main() -> Result<(), dialog_layout::Error> {
    let title = row(5, [label(3, "").grow(), button(13, "刷新").width(50)]);
    let edit = row(
        5,
        [
            label(4, "分组").width(23),
            field(EditableCombo, 10).grow(),
            widget(DefaultButton, 11, "保存分组").width(63),
            button(12, "取消分组").width(63),
        ],
    );
    let buttons = row(
        5,
        [
            button(15, "查看折叠图标").width(80),
            button(14, "恢复全部并暂停").width(92),
            spacer(),
            button(2, "关闭").width(52),
        ],
    );
    let body = column(
        6,
        [title, edit, label(16, ""), field(Report, 1).height(140).grow(), buttons],
    );
    Dialog::new(101, "设置分组 · TrayGroups", 382)
        .font("Microsoft YaHei UI", 9)
        .minimize()
        .compile_app(body.padding(9))
}

#[cfg(not(windows))]
fn main() {}
