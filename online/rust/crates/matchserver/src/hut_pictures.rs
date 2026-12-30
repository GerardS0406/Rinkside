//! `GET /hut-picture/players/<n>.png` and `/hut-picture/teams/<n>.png`: the card site's pictures for the game's F1 menu. The site has
//! them as WebP, which the game can't decode under Proton.

use std::collections::HashMap;
use std::io::{Cursor, Read};
use std::sync::Mutex;
use std::time::{Duration, Instant};

use bytes::Bytes;

const SITE: &str = "https://rinkside-hut-db.vercel.app/img";
const MOST_BYTES: u64 = 1 << 20;
const MOST_SIDE: u32 = 512;
const KEPT: usize = 1000;
/// A picture that isn't there, or didn't come, is asked for again after this.
const RETRY: Duration = Duration::from_secs(600);

#[derive(Default)]
pub struct HutPictures {
    kept: Mutex<HashMap<String, (Option<Bytes>, Instant)>>,
}

impl HutPictures {
    /// `name` is "players/8476.png" or "teams/12.png". Blocking.
    pub fn png(&self, name: &str) -> Option<Bytes> {
        let (kind, n) = name.strip_suffix(".png")?.split_once('/')?;
        if !matches!(kind, "players" | "teams") || n.is_empty() || n.len() > 8 || !n.bytes().all(|b| b.is_ascii_digit()) {
            return None;
        }
        let key = format!("{kind}/{n}");
        if let Some((png, at)) = self.kept.lock().unwrap().get(&key) {
            if png.is_some() || at.elapsed() < RETRY {
                return png.clone();
            }
        }
        let png = fetch(&format!("{SITE}/{key}.webp")).and_then(|webp| to_png(&webp)).map(Bytes::from);
        let mut kept = self.kept.lock().unwrap();
        if kept.len() >= KEPT {
            if let Some(oldest) = kept.iter().min_by_key(|(_, (_, at))| *at).map(|(k, _)| k.clone()) {
                kept.remove(&oldest);
            }
        }
        kept.insert(key, (png.clone(), Instant::now()));
        png
    }
}

fn fetch(url: &str) -> Option<Vec<u8>> {
    let r = ureq::AgentBuilder::new().timeout(Duration::from_secs(5)).build().get(url).set("User-Agent", "RinkSide (HUT pictures)").call().ok()?;
    let mut raw = Vec::new();
    r.into_reader().take(MOST_BYTES).read_to_end(&mut raw).ok()?;
    Some(raw)
}

fn to_png(webp: &[u8]) -> Option<Vec<u8>> {
    let mut from = image_webp::WebPDecoder::new(Cursor::new(webp)).ok()?;
    let (w, h) = from.dimensions();
    if w > MOST_SIDE || h > MOST_SIDE {
        return None;
    }
    let mut pixels = vec![0; from.output_buffer_size()?];
    from.read_image(&mut pixels).ok()?;
    let mut out = Vec::new();
    let mut to = png::Encoder::new(&mut out, w, h);
    to.set_color(if from.has_alpha() { png::ColorType::Rgba } else { png::ColorType::Rgb });
    to.write_header().ok()?.write_image_data(&pixels).ok()?;
    Some(out)
}
