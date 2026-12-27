//! Reads a resource's map tab picture, which Windows does with WIC. The file comes from a server,
//! so it is decoded by the `png` crate and bounded before any pixel is allocated.

use std::io::Cursor;

/// The picture as RGBA8, or `None` if it is not a PNG of at most `max_side` per side.
pub fn decode(file: &[u8], max_side: u32) -> Option<(Vec<u8>, u32, u32)> {
    let limits = png::Limits { bytes: 16 << 20 };
    let mut decoder = png::Decoder::new_with_limits(Cursor::new(file), limits);
    decoder.set_transformations(png::Transformations::normalize_to_color8() | png::Transformations::ALPHA);
    let mut reader = decoder.read_info().ok()?;
    let (width, height) = reader.info().size();
    if width == 0 || height == 0 || width > max_side || height > max_side {
        return None;
    }
    let mut pixels = vec![0; reader.output_buffer_size()?];
    let frame = reader.next_frame(&mut pixels).ok()?;
    pixels.truncate(frame.buffer_size());
    let rgba = match frame.color_type {
        png::ColorType::Rgba => pixels,
        png::ColorType::GrayscaleAlpha => pixels.chunks_exact(2).flat_map(|p| [p[0], p[0], p[0], p[1]]).collect(),
        _ => return None,
    };
    Some((rgba, frame.width, frame.height))
}

/// `out` holds `max_side * max_side * 4` bytes.
///
/// # Safety
/// `file` is readable for `len` bytes, `out` writable for the size above, `width` and `height` writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vimp_png_decode(file: *const u8, len: usize, max_side: u32, out: *mut u8, width: *mut u32, height: *mut u32) -> bool {
    let file = unsafe { std::slice::from_raw_parts(file, len) };
    let Ok(Some((rgba, w, h))) = std::panic::catch_unwind(|| decode(file, max_side)) else {
        return false;
    };
    unsafe {
        std::ptr::copy_nonoverlapping(rgba.as_ptr(), out, rgba.len());
        width.write(w);
        height.write(h);
    }
    true
}

#[cfg(test)]
mod tests {
    use super::*;

    fn png(width: u32, height: u32, color: png::ColorType, data: &[u8]) -> Vec<u8> {
        let mut file = Vec::new();
        let mut encoder = png::Encoder::new(&mut file, width, height);
        encoder.set_color(color);
        encoder.set_depth(png::BitDepth::Eight);
        encoder.write_header().unwrap().write_image_data(data).unwrap();
        file
    }

    #[test]
    fn every_colour_type_comes_out_as_rgba() {
        let grey = png(2, 1, png::ColorType::Grayscale, &[10, 20]);
        assert_eq!(decode(&grey, 4).unwrap(), (vec![10, 10, 10, 255, 20, 20, 20, 255], 2, 1));
        let rgb = png(1, 1, png::ColorType::Rgb, &[1, 2, 3]);
        assert_eq!(decode(&rgb, 4).unwrap().0, vec![1, 2, 3, 255]);
    }

    #[test]
    fn too_large_and_broken_files_are_refused() {
        let wide = png(5, 1, png::ColorType::Grayscale, &[0; 5]);
        assert!(decode(&wide, 4).is_none());
        assert!(decode(&wide[..wide.len() / 2], 8).is_none());
        assert!(decode(b"not a png", 4).is_none());
    }
}
