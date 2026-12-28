use std::io::{self, IsTerminal, Write};

use group_kit::command::words;
#[cfg(windows)]
pub fn console() -> io::Result<()> {
    use std::os::windows::io::IntoRawHandle;
    use windows_sys::Win32::System::Console::*;
    for (kind, name) in [
        (STD_INPUT_HANDLE, "CONIN$"),
        (STD_OUTPUT_HANDLE, "CONOUT$"),
        (STD_ERROR_HANDLE, "CONOUT$"),
    ] {
        let handle = std::fs::OpenOptions::new().read(true).write(true).open(name)?;
        if unsafe { SetStdHandle(kind, handle.into_raw_handle()) } == 0 {
            return Err(io::Error::last_os_error());
        }
    }
    Ok(())
}
pub fn run() -> io::Result<()> {
    let stdin = io::stdin();
    let interactive = stdin.is_terminal();
    if interactive {
        println!("PlugHelm  ·  命令行管理\n\ntree  查看分组    status ID  查看状态    help  所有命令    quit  返回\n");
        super::execute(&["tree".into()]);
    }
    loop {
        if interactive {
            print!("\nph › ");
            io::stdout().flush()?;
        }
        let mut line = String::new();
        if stdin.read_line(&mut line)? == 0 || line.trim() == "quit" {
            return Ok(());
        }
        match words(&line) {
            Ok(mut args) if !args.is_empty() => {
                if args[0] == "ph" {
                    args.remove(0);
                }
                super::execute(&args);
            }
            Err(e) => eprintln!("{e}"),
            _ => (),
        }
    }
}
