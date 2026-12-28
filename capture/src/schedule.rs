use peer::Result;
use windows_sys::Win32::Foundation::SYSTEMTIME;

// Wall-clock minutes since the epoch of the Gregorian calendar. All intervals
// restart at local midnight, even when they do not divide 1440.
fn minute(t: &SYSTEMTIME) -> u64 {
    let mut y = t.wYear as u64;
    let m = t.wMonth as u64;
    y -= u64::from(m <= 2);
    let month = if m > 2 { m - 3 } else { m + 9 };
    let day = 365 * y + y / 4 - y / 100 + y / 400 + (153 * month + 2) / 5 + t.wDay as u64;
    day * 1440 + t.wHour as u64 * 60 + t.wMinute as u64
}

pub fn next(t: &SYSTEMTIME, interval: u32) -> (u64, u64) {
    let now = minute(t);
    let interval = interval as u64;
    let delta = (interval - now % 1440 % interval).min(1440 - now % 1440);
    (
        now + delta,
        delta * 60000 - t.wSecond as u64 * 1000 - t.wMilliseconds as u64,
    )
}

pub fn due(t: &SYSTEMTIME, slot: u64) -> bool {
    minute(t) == slot && t.wSecond < 5
}

pub fn format(pattern: &str, t: &SYSTEMTIME) -> Result<String> {
    let mut result = String::new();
    let mut chars = pattern.chars().peekable();
    while let Some(c) = chars.next() {
        if matches!(c, '\'' | '"') {
            loop {
                let literal = chars.next().ok_or("file_name_format")?;
                if literal == c {
                    break;
                }
                result.push(literal);
            }
            continue;
        }
        let mut n = 1;
        while chars.next_if_eq(&c).is_some() {
            n += 1;
        }
        let width = n.min(if c == 'f' { 3 } else { 6 });
        let value = match c {
            'y' if n == 2 => t.wYear % 100,
            'y' => t.wYear,
            'M' => t.wMonth,
            'd' => t.wDay,
            'H' => t.wHour,
            'h' => (t.wHour + 11) % 12 + 1,
            'm' => t.wMinute,
            's' => t.wSecond,
            'f' => t.wMilliseconds / [100, 10, 1][width - 1],
            _ => {
                result.extend(std::iter::repeat_n(c, n));
                continue;
            }
        };
        result.push_str(&format!("{value:0width$}"));
    }
    let stem = result
        .split('.')
        .next()
        .unwrap_or_default()
        .trim_end()
        .to_ascii_uppercase();
    if result.is_empty()
        || result.encode_utf16().count() > 150
        || result.ends_with(['.', ' '])
        || result.contains(['<', '>', ':', '"', '/', '\\', '|', '?', '*'])
        || result.chars().any(char::is_control)
        || matches!(stem.as_str(), "NUL" | "CON" | "PRN" | "AUX")
        || (stem.len() == 4
            && (stem.starts_with("COM") || stem.starts_with("LPT"))
            && stem.as_bytes()[3].is_ascii_digit())
    {
        return Err("file_name_format");
    }
    Ok(result)
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn boundary_and_no_catchup() {
        let mut t = SYSTEMTIME {
            wYear: 2026,
            wMonth: 12,
            wDay: 31,
            wHour: 23,
            wMinute: 59,
            wSecond: 59,
            wMilliseconds: 999,
            ..Default::default()
        };
        let (slot, delay) = next(&t, 17);
        assert_eq!(delay, 1);
        t = SYSTEMTIME {
            wYear: 2027,
            wMonth: 1,
            wDay: 1,
            ..Default::default()
        };
        assert!(due(&t, slot));
        assert_eq!(next(&t, 10).1, 600000);
        t.wSecond = 8;
        assert!(!due(&t, slot));
        t.wHour = 20;
        t.wMinute = 9;
        assert_eq!(next(&t, 10).1, 52000);
        assert_eq!(format("HH-mm", &t).unwrap(), "20-09");
        assert_eq!(
            format("yyyy-MM-dd_hh-mm-ss-fff", &t).unwrap(),
            "2027-01-01_08-09-08-000"
        );
        for bad in ["../escape", "NUL", "HH:mm", "'open"] {
            assert!(format(bad, &t).is_err());
        }
    }
}
