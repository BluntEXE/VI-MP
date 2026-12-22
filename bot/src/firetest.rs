//! `--scenario fire`: a player burns and is put out (W2), measured with bots over the network, no game.
//!
//! Each round is a player who burns for 3 s, one who watches, and one who comes while they burn. The player's game tells
//! it as client/grime.h does: at the first send at least 0.5 s after the last one (NODE_GRIME).

use std::net::SocketAddr;
use std::time::{Duration, Instant};

use crate::ramtest::Bot;
use vimp_proto::{appearance, grime, read_grime, Pose, GRIME_ON_FIRE, GRIME_TELLS_FIRE, NODE_APPEARANCE, NODE_GRIME};

const BURN_MS: u64 = 3_000;
const SEND_MS: u64 = 500;

/// ms until the watcher saw the fire, and saw it out. The late one must see it too.
fn round(i: usize, ping: u64, server: SocketAddr, ped: u64) -> Result<(u64, u64), String> {
    let start = Instant::now();
    let name = |n: &str| format!("fire{i}{n}");
    let mut b: Vec<Bot> = ["burns", "watcher"].iter().map(|n| Bot::new(&name(n), server, ping / 2)).collect();
    let y = 80_000.0 + 1_000.0 * i as f32;
    let (mut dressed, mut next_pose, mut burns_at) = (0, 0, None);
    let (mut sent, mut sent_at) = (None, 0);
    let (mut lit, mut late_lit, mut out) = (None, false, None);
    loop {
        let now = start.elapsed().as_millis() as u64;
        for x in &mut b {
            x.pump(now);
            if let Some(why) = &x.cl.refused {
                return Err(format!("refused: {why}"));
            }
        }
        if now > 20_000 {
            return Err(format!("took more than 20 s (seen burning: {lit:?}, by the late one: {late_lit})"));
        }
        std::thread::sleep(Duration::from_millis(4));
        let ids: Vec<u16> = b.iter().map_while(|x| x.cl.id).collect();
        while dressed < ids.len() {
            b[dressed].cl.set_node(ids[dressed], NODE_APPEARANCE, appearance(ped, 0));
            dressed += 1;
        }
        if now >= next_pose {
            next_pose = now + 50;
            for (k, id) in ids.iter().enumerate() {
                b[k].cl.send_move(*id, Pose { pos: [4.0 * k as f32, y, 20.0], ..Pose::default() }, now);
            }
        }
        if ids.len() < 2 {
            continue;
        }
        let fire = |x: &Bot| x.cl.remotes.get(&ids[0]).and_then(|r| r.nodes.get(&NODE_GRIME)).and_then(|n| read_grime(&n.1)).map(|g| g.1 & GRIME_ON_FIRE != 0);
        if burns_at.is_none() && fire(&b[1]) == Some(false) {
            burns_at = Some(now + 700);
        }
        let burning = burns_at.is_some_and(|t| now >= t && now < t + BURN_MS);
        if sent != Some(burning) && (sent.is_none() || now >= sent_at + SEND_MS) {
            (sent, sent_at) = (Some(burning), now);
            b[0].cl.set_node(ids[0], NODE_GRIME, grime(0, GRIME_TELLS_FIRE | if burning { GRIME_ON_FIRE } else { 0 }));
        }
        let Some(t) = burns_at else { continue };
        if b.len() == 2 && now >= t + 500 {
            b.push(Bot::new(&name("late"), server, ping / 2));
            continue;
        }
        if lit.is_none() && fire(&b[1]) == Some(true) {
            lit = Some(now - t);
        }
        late_lit |= b.len() > 2 && fire(&b[2]) == Some(true);
        if out.is_none() && now > t + BURN_MS && fire(&b[1]) == Some(false) {
            out = Some(now - t - BURN_MS);
        }
        if let (Some(lit), Some(gone), Some(false)) = (lit, out, b.get(2).and_then(fire)) {
            for x in &mut b {
                let bye = x.cl.bye();
                let _ = x.sock.send_to(&bye, server);
            }
            return if late_lit { Ok((lit, gone)) } else { Err("who came while they burned did not see it".into()) };
        }
    }
}

/// Runs the rounds at once; the exit code.
pub fn run(server: SocketAddr, ped: u64) -> i32 {
    let rounds: Vec<_> = [0u64, 40, 100, 200]
        .into_iter()
        .enumerate()
        .map(|(i, ping)| (ping, std::thread::spawn(move || round(i, ping, server, ped))))
        .collect();
    let mut bad = 0;
    for (ping, t) in rounds {
        let r = t.join().unwrap_or_else(|_| Err("the round stopped".into()));
        let ok = matches!(r, Ok((lit, out)) if lit.max(out) < 2 * ping + 200);
        bad += i32::from(!ok);
        match r {
            Ok((lit, out)) => println!(
                "fire: ping {ping:>3} ms: seen burning after {lit} ms, by who came later too, and out after {out} ms{}",
                if ok { "" } else { ": FAILED" }
            ),
            Err(e) => println!("fire: ping {ping:>3} ms: FAILED: {e}"),
        }
    }
    println!("fire: {}", if bad == 0 { "ok".into() } else { format!("{bad} rounds FAILED") });
    i32::from(bad != 0)
}
