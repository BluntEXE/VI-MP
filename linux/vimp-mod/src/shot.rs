//! TakeVimpScreenshot. PengVIn hands over the game's frame, without any mod's drawings (so no resource pages),
//! and a thread of our own shrinks it and makes the JPEG. The Windows half is client/frame_capture.cpp.
use std::collections::VecDeque;
use std::ffi::{CStr, c_char, c_void};
use std::sync::{Mutex, MutexGuard};
use std::time::{Duration, Instant};

const MOST_WAITING: usize = 8;
const WAIT: Duration = Duration::from_secs(5);

struct Ask {
    id: u32,
    width: u32,
    quality: f32,
    error: String,
}

struct Done {
    id: u32,
    data: String,
    error: String,
}

struct Queue {
    asked: VecDeque<Ask>,
    grabbing: Option<(Ask, Instant)>,
    encoding: Option<u32>,
    done: Vec<Done>,
    next: u32,
}

static QUEUE: Mutex<Queue> = Mutex::new(Queue { asked: VecDeque::new(), grabbing: None, encoding: None, done: Vec::new(), next: 0 });

fn queue() -> MutexGuard<'static, Queue> {
    QUEUE.lock().unwrap_or_else(|e| e.into_inner())
}

impl Queue {
    fn fail(&mut self, id: u32, why: &str) {
        self.done.push(Done { id, data: String::new(), error: why.to_owned() });
    }
}

/// The size the picture is made: `most` wide at most (never wider than the frame), the frame's shape kept.
fn size_for(w: u32, h: u32, most: u32) -> (u32, u32) {
    let out = w.min(if most == 0 { 1280 } else { most.clamp(64, 3840) });
    let tall = (u64::from(h) * u64::from(out) + u64::from(w) / 2) / u64::from(w.max(1));
    (out, (tall as u32).max(1))
}

/// RGBA pixels to RGB at a smaller size, each pixel the average of those it covers.
fn shrink(rgba: &[u8], w: u32, h: u32, tw: u32, th: u32) -> Vec<u8> {
    let (w, h, tw, th) = (w as usize, h as usize, tw as usize, th as usize);
    let mut out = Vec::with_capacity(tw * th * 3);
    for y in 0..th {
        let (top, bottom) = (y * h / th, ((y + 1) * h).div_ceil(th));
        for x in 0..tw {
            let (left, right) = (x * w / tw, ((x + 1) * w).div_ceil(tw));
            let mut sum = [0usize; 3];
            for row in top..bottom {
                for px in rgba[(row * w + left) * 4..(row * w + right) * 4].chunks_exact(4) {
                    for c in 0..3 {
                        sum[c] += usize::from(px[c]);
                    }
                }
            }
            let n = (bottom - top) * (right - left);
            out.extend(sum.map(|s| ((s + n / 2) / n) as u8));
        }
    }
    out
}

fn base64(bytes: &[u8], out: &mut String) {
    const SET: &[u8; 64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for chunk in bytes.chunks(3) {
        let n = chunk.iter().enumerate().fold(0u32, |n, (i, &b)| n | u32::from(b) << (16 - 8 * i));
        for i in 0..4 {
            out.push(if i <= chunk.len() { SET[(n >> (18 - 6 * i) & 63) as usize] as char } else { '=' });
        }
    }
}

fn picture(rgba: &[u8], w: u32, h: u32, most: u32, quality: f32) -> Result<String, String> {
    if w == 0 || h == 0 || rgba.len() != w as usize * h as usize * 4 {
        return Err("the game's frame could not be read".to_owned());
    }
    let (tw, th) = size_for(w, h, most);
    let rgb = shrink(rgba, w, h, tw, th);
    let mut file = Vec::new();
    let q = (quality * 100.0).round().clamp(1.0, 100.0) as u8;
    let (tw, th) = (u16::try_from(tw).map_err(|e| e.to_string())?, u16::try_from(th).map_err(|e| e.to_string())?);
    jpeg_encoder::Encoder::new(&mut file, q)
        .encode(&rgb, tw, th, jpeg_encoder::ColorType::Rgb)
        .map_err(|e| format!("JPEG encoding failed: {e}"))?;
    let mut uri = String::from("data:image/jpeg;base64,");
    base64(&file, &mut uri);
    Ok(uri)
}

/// Moves the oldest request along. Called from the script thread, every time it asks for results.
fn step(q: &mut Queue) {
    let Some(host) = crate::host::host() else { return };
    let gpu = host.gpu_ext();
    if let Some((ask, at)) = q.grabbing.take() {
        match gpu.card_grab_take_cropped() {
            Some((seq, w, h, _, rgba)) if seq == ask.id => {
                q.encoding = Some(ask.id);
                std::thread::spawn(move || {
                    let made = picture(&rgba, w, h, ask.width, ask.quality);
                    let mut q = queue();
                    // Gone if the resource that asked has stopped meanwhile.
                    if q.encoding.take_if(|id| *id == ask.id).is_some() {
                        match made {
                            Ok(data) => q.done.push(Done { id: ask.id, data, error: String::new() }),
                            Err(why) => q.fail(ask.id, &why),
                        }
                    }
                });
            }
            _ if at.elapsed() > WAIT => q.fail(ask.id, "the game gave no frame"),
            _ => q.grabbing = Some((ask, at)),
        }
    }
    if q.grabbing.is_none() && q.encoding.is_none() {
        if let Some(ask) = q.asked.pop_front() {
            if ask.error.is_empty() {
                gpu.card_grab_request_cropped(ask.id, None);
                q.grabbing = Some((ask, Instant::now()));
            } else {
                q.fail(ask.id, &ask.error);
            }
        }
    }
}

/// The request's number, or 0 when too many wait. An `error` answers it without taking a picture.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vimp_shot_ask(width: u32, quality: f32, error: *const c_char) -> u32 {
    let error = if error.is_null() { String::new() } else { unsafe { CStr::from_ptr(error) }.to_string_lossy().into_owned() };
    let mut q = queue();
    if q.asked.len() + usize::from(q.grabbing.is_some()) + usize::from(q.encoding.is_some()) >= MOST_WAITING {
        return 0;
    }
    q.next = q.next.wrapping_add(1).max(1);
    let id = q.next;
    q.asked.push_back(Ask { id, width, quality, error });
    step(&mut q);
    id
}

#[unsafe(no_mangle)]
pub extern "C" fn vimp_shot_cancel(id: u32) {
    let mut q = queue();
    q.asked.retain(|a| a.id != id);
    q.done.retain(|d| d.id != id);
    if q.grabbing.as_ref().is_some_and(|(a, _)| a.id == id) {
        q.grabbing = None;
    }
    let _ = q.encoding.take_if(|e| *e == id);
}

type Got = unsafe extern "C" fn(*mut c_void, u32, *const u8, usize, *const u8, usize);

/// Hands one finished picture to `got`; false when none is ready.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vimp_shot_take(got: Got, user: *mut c_void) -> bool {
    let done = {
        let mut q = queue();
        step(&mut q);
        q.done.pop()
    };
    let Some(d) = done else { return false };
    unsafe { got(user, d.id, d.data.as_ptr(), d.data.len(), d.error.as_ptr(), d.error.len()) };
    true
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn sizes_keep_the_shape_and_never_grow() {
        assert_eq!(size_for(1920, 1080, 960), (960, 540));
        assert_eq!(size_for(800, 600, 1920), (800, 600));
        assert_eq!(size_for(1920, 1080, 0), (1280, 720));
    }

    #[test]
    fn shrinking_averages_and_drops_alpha() {
        let rgba = [0, 10, 20, 0, 100, 30, 40, 0, 0, 10, 20, 0, 100, 30, 40, 0];
        assert_eq!(shrink(&rgba, 2, 2, 1, 1), [50, 20, 30]);
        assert_eq!(shrink(&rgba, 2, 2, 2, 2), [0, 10, 20, 100, 30, 40, 0, 10, 20, 100, 30, 40]);
    }

    #[test]
    fn base64_pads() {
        let mut s = String::new();
        for input in [&b"M"[..], b"Ma", b"Man"] {
            base64(input, &mut s);
            s.push(' ');
        }
        assert_eq!(s, "TQ== TWE= TWFu ");
    }

    #[test]
    fn a_frame_becomes_a_jpeg_data_uri() {
        let uri = picture(&[200; 320 * 180 * 4], 320, 180, 160, 0.8).unwrap();
        assert!(uri.starts_with("data:image/jpeg;base64,/9j/"), "{}", &uri[..40]);
        assert!(picture(&[0; 7], 2, 1, 0, 0.9).is_err());
    }
}
