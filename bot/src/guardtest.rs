//! `--scenario guard`: a server script cancels explosions and hits (explosionEvent, vehicleDamageEvent), measured with
//! bots over the network, no game. The server runs `--cfg testdata/guard/server.cfg`.
//!
//! One makes an explosion by another and their car, then sends the hits its game reads off the copies. First one the
//! resource cancels: the other must be told of nothing. Then one it lets through: of everything. Then a burst tyre alone,
//! which the resource cancels too.

use std::net::SocketAddr;
use std::time::{Duration, Instant};

use crate::ramtest::Bot;
use vimp_proto::{appearance, blob, explosion, Pose, ENTITY_VEHICLE, EVENT_EXPLOSION, NODE_APPEARANCE};

const HARM_MS: u64 = 200;
/// Between one step and the next: well past what a cancelled explosion takes with it.
const STEP_MS: u64 = 2_500;

/// How long after each was sent the other was told, ms: the explosion, the hit, the broken window.
type Got = [u64; 3];

fn round(i: usize, ping: u64, server: SocketAddr, model: u64, ped: u64) -> Result<Got, String> {
    let start = Instant::now();
    let mut b: Vec<Bot> = ["one", "two"].iter().map(|n| Bot::new(&format!("guard{i}{n}"), server, ping / 2)).collect();
    let y = 140_000.0 + 1_000.0 * i as f32;
    let pose = |x: f32| Pose { pos: [x, y, 20.0], ..Pose::default() };
    let (mut said, mut next_pose, mut go, mut step) = (false, 0, None, 0);
    let mut got: [Option<u64>; 3] = [None; 3];
    loop {
        let now = start.elapsed().as_millis() as u64;
        for x in &mut b {
            x.pump(now);
            if let Some(why) = &x.cl.refused {
                return Err(format!("refused: {why}"));
            }
        }
        if now > 25_000 {
            return Err(format!("took more than 25 s (step {step}, {got:?})"));
        }
        std::thread::sleep(Duration::from_millis(2));
        let (Some(one), Some(two)) = (b[0].cl.id, b[1].cl.id) else { continue };
        if !said {
            said = true;
            for (x, id) in b.iter_mut().zip([one, two]) {
                x.cl.set_node(id, NODE_APPEARANCE, appearance(ped, 0));
                x.cl.send_blob(blob::KIND_HELLO_COMBAT, &[]);
                x.cl.hello_vehicles();
                x.cl.send_blob(blob::KIND_HELLO_VEH_HITS, &[]);
            }
            b[1].cl.claim(1, ENTITY_VEHICLE);
        }
        let Some(car) = b[1].cl.mine.get(&1).copied() else { continue };
        if now >= next_pose {
            if next_pose == 0 {
                b[1].cl.set_node(car, NODE_APPEARANCE, appearance(model, 0));
            }
            next_pose = now + 33;
            b[0].cl.send_move(one, pose(0.0), now);
            b[1].cl.send_move(two, pose(6.0), now);
            b[1].cl.send_vehicle_move(car, pose(8.0), now);
        }
        let ready = b.iter().all(|x| [blob::KIND_HELLO_COMBAT, blob::KIND_HELLO_VEH_HITS].iter().all(|k| x.cl.blobs.iter().any(|m| m.0 == *k)))
            && b[0].cl.remotes.get(&car).is_some_and(|r| r.timeline.last_t().is_some());
        if ready && go.is_none() {
            go = Some(now + 1_000);
        }
        let Some(go) = go.filter(|&t| now >= t) else { continue };
        let boom = |x: &mut Bot, kind: i32| x.cl.event(one, EVENT_EXPLOSION, explosion([4.0, y, 20.0], kind, 0), now);
        let hits = |x: &mut Bot| {
            x.cl.send_blob(blob::KIND_HIT, &blob::hit(two, 60, 1));
            x.cl.send_blob(blob::KIND_VEH_HIT, &blob::veh_hit(car, 1, 0));
        };
        let due = |n: u64, extra: u64| now >= go + n * STEP_MS + extra;
        match step {
            0 => boom(&mut b[0], 4),
            1 if due(0, HARM_MS) => hits(&mut b[0]),
            2 if due(1, 0) => boom(&mut b[0], 0),
            3 if due(1, HARM_MS) => hits(&mut b[0]),
            4 if due(2, 0) => b[0].cl.send_blob(blob::KIND_VEH_HIT, &blob::veh_hit(car, 0, 1)),
            5 if due(3, 0) => {
                for x in &mut b {
                    let bye = x.cl.bye();
                    let _ = x.sock.send_to(&bye, server);
                }
                return match got {
                    [Some(a), Some(b), Some(c)] => Ok([a, b, c]),
                    _ => Err(format!("what was let through did not all come: {got:?}")),
                };
            }
            _ => step -= 1,
        }
        step += 1;
        let x = &b[1].cl;
        let count = |k: u8| x.blobs.iter().filter(|m| m.0 == k).count();
        let seen = [x.events.iter().filter(|e| e.2 == EVENT_EXPLOSION).count(), count(blob::KIND_HURT), count(blob::KIND_VEH_HIT)];
        for (k, what) in ["explosion", "hit", "broken window or tyre"].into_iter().enumerate() {
            let sent = go + STEP_MS + if k == 0 { 0 } else { HARM_MS };
            if seen[k] > 1 || (seen[k] == 1 && now < sent) {
                return Err(format!("a cancelled {what} came"));
            }
            if seen[k] == 1 {
                got[k].get_or_insert(now - sent);
            }
        }
    }
}

/// Runs the rounds at once; the exit code.
pub fn run(server: SocketAddr, model: u64, ped: u64) -> i32 {
    let rounds: Vec<_> = [0u64, 40, 100, 200]
        .into_iter()
        .enumerate()
        .map(|(i, ping)| (ping, std::thread::spawn(move || round(i, ping, server, model, ped))))
        .collect();
    let mut bad = 0;
    for (ping, t) in rounds {
        match t.join().unwrap_or_else(|_| Err("the round stopped".into())) {
            Ok([a, b, c]) => println!(
                "guard: ping {ping:>3} ms: nothing of the cancelled explosion, its hits or the burst tyre came; of the one let through, the explosion after {a} ms, its hit after {b}, the broken window after {c}"
            ),
            Err(e) => {
                bad += 1;
                println!("guard: ping {ping:>3} ms: FAILED: {e}");
            }
        }
    }
    println!("guard: {}", if bad == 0 { "ok".into() } else { format!("{bad} rounds FAILED") });
    i32::from(bad != 0)
}
