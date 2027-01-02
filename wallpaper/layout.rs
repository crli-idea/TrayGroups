#[cfg(windows)]
use dialog_layout::{
    column, row,
    win32::{Widget::*, *},
};
#[cfg(windows)]
fn main() -> Result<(), dialog_layout::Error> {
    let screens = row(
        5,
        [
            field(ComboBox, 10).grow(),
            button(11, "识别屏幕").width(60),
            button(12, "重新读取").width(60),
        ],
    );
    let image = column(
        5,
        [
            label(21, ""),
            field(Paragraph, 22).height(28).grow(),
            row(5, [button(13, "选择图片…").grow(), button(14, "取消指定").grow()]),
            button(15, "使用当前壁纸"),
        ],
    );
    let preview = row(
        9,
        [field(Bitmap, 20).width(164).height(92).grow(), image.width(164).grow()],
    )
    .grow();
    let options = form(
        44,
        [
            ("屏幕方向", field(ComboBox, 19)),
            ("壁纸布局", field(ComboBox, 17)),
            ("屏幕名称", field(TextBox, 25)),
        ],
    );
    let help = column(
        6,
        [
            label(24, ""),
            label(0, "布局对所有屏幕生效"),
            widget(CheckBox, 26, "插件启动时应用"),
        ],
    );
    let settings = row(9, [options.width(164).grow(), help.width(164).grow()]);
    let actions = row(
        5,
        [
            button(18, "保存").width(52),
            widget(DefaultButton, 1, "保存并应用").width(75),
            button(2, "关闭").width(52),
        ],
    );
    let footer = row(
        5,
        [
            field(Paragraph, 23).height(25).grow(),
            actions.frame(None, [0, 4, 0, 5]),
        ],
    );
    let body = column(7, [screens, preview, settings, footer]);
    Dialog::new(101, "显示器设置 · TrayGroups", 376)
        .font("Microsoft YaHei UI", 9)
        .minimize()
        .compile_app(body.padding(9))
}

#[cfg(not(windows))]
fn main() {}
