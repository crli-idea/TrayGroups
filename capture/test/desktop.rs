use super::*;
#[test]
fn landscape_portrait_gap() {
    let monitors = [
        RECT {
            left: -1080,
            top: 240,
            right: 0,
            bottom: 2160,
        },
        RECT {
            left: 0,
            top: 0,
            right: 3840,
            bottom: 2160,
        },
    ];
    let area = union(&monitors);
    assert_eq!(
        (area.left, area.top, area.right - area.left, area.bottom - area.top),
        (-1080, 0, 4920, 2160)
    );
}

#[test]
fn png_pixels_with_odd_stride_and_offset_screens() {
    // A private GDI surface tests the real capture/PNG path even on a locked machine.
    let source = Strip::new(5).unwrap();
    unsafe {
        for y in 0..3 {
            for x in 0..5 {
                SetPixel(
                    source.mem,
                    x,
                    y,
                    if x < 2 {
                        0x0000ff
                    } else if y == 0 {
                        0x00ff00
                    } else {
                        0xff0000
                    },
                );
            }
        }
        GdiFlush();
    }
    let displays = [
        RECT {
            left: 0,
            top: 1,
            right: 2,
            bottom: 3,
        },
        RECT {
            left: 2,
            top: 0,
            right: 5,
            bottom: 3,
        },
    ];
    let mut bytes = Vec::new();
    assert_eq!(encode(&mut bytes, &displays, Some(source.mem)).unwrap(), (5, 3));
    let mut reader = png::Decoder::new(&bytes[..]).read_info().unwrap();
    let mut pixels = vec![0; reader.output_buffer_size()];
    reader.next_frame(&mut pixels).unwrap();
    assert_eq!(pixels.len(), 45);
    assert_eq!(&pixels[..6], &[0; 6]);
    assert_eq!(&pixels[6..15], &[0, 255, 0].repeat(3));
    for line in pixels[15..].as_chunks::<15>().0 {
        assert_eq!(&line[..6], &[255, 0, 0].repeat(2));
        assert_eq!(&line[6..], &[0, 0, 255].repeat(3));
    }
}

#[test]
fn existing_image_is_never_replaced() {
    let dir = std::env::current_exe()
        .unwrap()
        .parent()
        .unwrap()
        .join(format!("publish-{}", std::process::id()));
    fs::create_dir(&dir).unwrap();
    let tmp = dir.join("shot.tmp");
    let first = dir.join("00-00.png");
    let second = dir.join("00-00_2.png");
    fs::write(&first, b"original").unwrap();
    fs::write(&tmp, b"new").unwrap();
    assert!(!publish(&tmp, &first).unwrap());
    assert!(publish(&tmp, &second).unwrap());
    assert_eq!(fs::read(&first).unwrap(), b"original");
    assert_eq!(fs::read(&second).unwrap(), b"new");
    assert!(!tmp.exists());
    fs::remove_file(first).unwrap();
    fs::remove_file(second).unwrap();
    fs::remove_dir(dir).unwrap();
}
