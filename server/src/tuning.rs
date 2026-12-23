//! Session-local vehicle equipment. The owner submits full snapshots, including
//! linked definitions. The server never attempts to expand or name a preset.

use super::{vehicle_snapshot::{Sync, BURST, RATE}, Core, Entity, Player};
use std::collections::BTreeMap;
use vimp_proto::blob;

pub(super) struct Snapshot {
    pub(super) revision: u32,
    pub(super) parts: blob::Equipment,
}

impl Player {
    pub(super) fn hello_tuning(&mut self, id: u16, entities: &BTreeMap<u16, Entity>) {
        super::push_blob(&mut self.tx, blob::KIND_HELLO_TUNING, &[]);
        self.tuning = Some(Sync::new(self, id, entities, |e| e.tuning.is_some()));
    }

    pub(super) fn queue_tuning(&mut self, net: u16) {
        if let Some(sync) = &mut self.tuning {
            sync.pending.insert(net);
        }
    }
}

impl Core {
    pub(super) fn on_tuning(&mut self, id: u16, body: &[u8]) {
        let Some(p) = self.players.get_mut(&id) else { return };
        let Some(sync) = &mut p.tuning else { return };
        if !sync.writes.take(self.now, RATE, BURST) {
            return;
        }
        let Some((net, epoch, revision, parts)) = blob::read_tuning(body) else { return };
        let Some((_, player)) = self.entities.get(&id).and_then(|e| e.pose) else { return };
        let Some(e) = self.entities.get_mut(&net) else { return };
        if !e.accepts_snapshot(id, p, player, epoch, parts.model) {
            return;
        }
        let current = e.tuning.as_ref().map_or(0, |s| s.revision);
        if revision != current.wrapping_add(1).max(1) {
            // Recover a missed echo or handover without publishing a stale copy to observers.
            if current != 0 {
                p.queue_tuning(net);
            }
            return;
        }
        e.tuning = Some(Box::new(Snapshot { revision, parts }));
        p.queue_tuning(net);
        for viewer in self.seers_of(net) {
            if let Some(peer) = self.players.get_mut(&viewer) {
                peer.queue_tuning(net);
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{Config, OWNER_REACH};
    use vimp_proto::{appearance, Item, Msg, Pose, ENTITY_VEHICLE, NODE_APPEARANCE, VERSION};

    fn input(kind: u8, data: Vec<u8>) -> Item {
        Item::Blob { kind, more: false, data }
    }

    fn setup() -> (Core, u16, u16, u16) {
        let mut core = Core::new(Config::default());
        for port in [1, 2] {
            let hello = Msg::Hello { version: VERSION, name: format!("P{port}") };
            core.on_datagram(([127, 0, 0, 1], port).into(), &hello.encode(), 0);
        }
        let ids = core.player_ids();
        let (a, b) = (ids[0], ids[1]);
        core.on_item(a, Item::Claim { local: 1, kind: ENTITY_VEHICLE });
        let (&net, _) = core.entities.iter().find(|(_, e)| e.kind == ENTITY_VEHICLE).unwrap();
        core.on_item(a, Item::Node { net, node: NODE_APPEARANCE, version: 1, data: appearance(7, 0) });
        for e in core.entities.values_mut() {
            e.pose = Some((0, Pose::default()));
        }
        (core, a, b, net)
    }

    fn hello(core: &mut Core, id: u16) {
        core.on_item(id, input(blob::KIND_HELLO_VEHICLES, vec![]));
        core.on_item(id, input(blob::KIND_HELLO_TUNING, vec![]));
    }

    fn proposal(net: u16, epoch: u16, revision: u32, model: u64) -> Item {
        let parts = blob::Equipment { model, kit: 0, preset: 0, installed: Box::new([12, revision + 100, 8]) };
        input(blob::KIND_TUNING, blob::tuning(net, epoch, revision, &parts))
    }

    #[test]
    fn tuning_requires_capability_owner_reach_epoch_model_and_sequence() {
        let (mut core, a, b, net) = setup();
        let first = proposal(net, 0, 1, 7);
        core.on_item(a, input(blob::KIND_HELLO_TUNING, vec![]));
        core.on_item(a, input(blob::KIND_HELLO_VEHICLES, vec![]));
        core.on_item(a, input(blob::KIND_HELLO_TUNING, vec![1]));
        core.on_item(a, first.clone());
        assert!(core.players[&a].tuning.is_none() && core.entities[&net].tuning.is_none());
        hello(&mut core, a);
        hello(&mut core, b);
        core.on_item(b, first.clone());
        core.on_item(a, proposal(net, 1, 1, 7));
        core.on_item(a, proposal(net, 0, 2, 7));
        core.on_item(a, proposal(a, 0, 1, 7));
        core.on_item(a, proposal(net, 0, 1, 9));
        core.set_entity_routing_bucket(net, 1);
        core.on_item(a, first.clone());
        core.set_entity_routing_bucket(net, 0);
        core.entities.get_mut(&net).unwrap().pose.as_mut().unwrap().1.pos[0] = OWNER_REACH + 1.0;
        core.on_item(a, first.clone());
        assert!(core.entities[&net].tuning.is_none() && core.entities[&a].tuning.is_none());
        core.entities.get_mut(&net).unwrap().pose = Some((0, Pose::default()));
        core.on_item(a, first.clone());
        core.step(0);
        assert_eq!(core.entities[&net].tuning.as_ref().unwrap().parts.installed.as_ref(), [12, 101, 8]);
        core.on_item(a, first);
        assert!(core.players[&a].tuning.as_ref().unwrap().pending.contains(&net));
        assert!(core.players[&b].tuning.as_ref().unwrap().pending.is_empty());
        core.hand_over(net, b, blob::OWNER_DRIVER);
        core.on_item(a, proposal(net, 1, 2, 7));
        core.on_item(b, proposal(net, 0, 2, 7));
        assert_eq!(core.entities[&net].tuning.as_ref().unwrap().revision, 1);
        core.on_item(b, proposal(net, 1, 2, 7));
        assert_eq!(core.entities[&net].tuning.as_ref().unwrap().revision, 2);
        core.entities.get_mut(&net).unwrap().tuning.as_mut().unwrap().revision = u32::MAX;
        core.on_item(b, proposal(net, 1, 1, 7));
        assert_eq!(core.entities[&net].tuning.as_ref().unwrap().revision, 1);
        core.on_item(b, Item::Node { net, node: NODE_APPEARANCE, version: 2, data: appearance(7, 44) });
        assert!(core.entities[&net].tuning.is_some());
        core.on_item(b, Item::Node { net, node: NODE_APPEARANCE, version: 3, data: appearance(8, 0) });
        assert!(core.entities[&net].tuning.is_none());
    }

    #[test]
    fn tuning_throttles_coalesces_and_forgets_congested_entities() {
        let (mut core, a, b, net) = setup();
        hello(&mut core, a);
        hello(&mut core, b);
        core.step(0);
        let viewer = core.players.get_mut(&b).unwrap();
        viewer.tx.bulk_bps = 1;
        viewer.tx.push_bulk(blob::split(blob::KIND_FILE, &[1; 8000]));
        for revision in 1..=BURST as u32 + 1 {
            core.on_item(a, proposal(net, 0, revision, 7));
        }
        assert_eq!(core.entities[&net].tuning.as_ref().unwrap().revision, BURST as u32);
        core.step(150);
        core.on_item(a, proposal(net, 0, BURST as u32 + 1, 7));
        assert_eq!(core.entities[&net].tuning.as_ref().unwrap().revision, BURST as u32 + 1);
        let pending = |core: &Core| core.players[&b].tuning.as_ref().unwrap().pending.len();
        assert_eq!(pending(&core), 1);
        core.set_player_routing_bucket(b, 5);
        core.step(200);
        assert_eq!(pending(&core), 0);
        core.set_player_routing_bucket(b, 0);
        core.step(250);
        assert_eq!(pending(&core), 1);
        core.remove_entity(net);
        assert_eq!(pending(&core), 0);
    }
}
