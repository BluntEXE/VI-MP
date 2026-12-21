//! The mod items scripts fitted on a vehicle, in the entity's reliable NODE history. The whole list travels: its
//! owner or a server script replaces it, one revision at a time, and the latest one wins.

use super::{Core, Entity, Player, ScriptIn};
use std::collections::BTreeMap;
use vimp_proto::{blob, Item, VehMods, ENTITY_VEHICLE, NODE_VEH_MODS};

#[derive(Clone, Copy, PartialEq, Eq)]
pub(super) enum ModSync {
    Legacy,
    Waiting,
    Ready,
}

impl Player {
    pub(super) fn hello_mods(&mut self, id: u16, entities: &BTreeMap<u16, Entity>) {
        // As HELLO_PLATES: the answer must not be overtaken by the nodes it announces.
        if self.tx.bulk_waiting() != 0 {
            self.mods = ModSync::Waiting;
            return;
        }
        self.mods = ModSync::Ready;
        super::push_blob(&mut self.tx, blob::KIND_HELLO_VEH_MODS, &[]);
        self.replay_mods(id, entities);
    }

    pub(super) fn replay_mods(&mut self, id: u16, entities: &BTreeMap<u16, Entity>) {
        if self.mods != ModSync::Ready {
            return;
        }
        for (&net, e) in entities {
            if e.owner == id || self.sees.contains(&net) {
                self.send_mods(net, e);
            }
        }
    }

    pub(super) fn send_mods(&mut self, net: u16, e: &Entity) {
        if self.mods != ModSync::Ready || self.bucket != e.bucket {
            return;
        }
        if let Some((version, data)) = e.nodes.get(&NODE_VEH_MODS) {
            self.tx.push(Item::Node { net, node: NODE_VEH_MODS, version: *version, data: data.clone() });
        }
    }
}

impl Entity {
    fn next_mods_version(&self) -> u16 {
        self.nodes.get(&NODE_VEH_MODS).map_or(1, |(v, _)| v.wrapping_add(1))
    }
}

impl Core {
    /// Replace the vehicle's list, also before its first MOVE.
    pub fn set_vehicle_mods(&mut self, net: u16, mods: &VehMods) -> bool {
        let Some(e) = self.entities.get_mut(&net).filter(|e| e.kind == ENTITY_VEHICLE) else { return false };
        let Some(data) = mods.encode() else { return false };
        if e.nodes.get(&NODE_VEH_MODS).is_none_or(|(_, old)| *old != data) {
            e.nodes.insert(NODE_VEH_MODS, (e.next_mods_version(), data));
            self.publish_mods(net);
        }
        true
    }

    /// Called only for an owner that passed the ordinary NODE flood limits.
    pub(super) fn on_mods(&mut self, id: u16, net: u16, version: u16, data: Vec<u8>) {
        let Some(e) = self.entities.get_mut(&net) else { return };
        let Some(p) = self.players.get_mut(&id) else { return };
        if p.mods != ModSync::Ready || p.bucket != e.bucket || e.kind != ENTITY_VEHICLE {
            return;
        }
        let Some(mods) = VehMods::read(&data) else { return };
        if version != e.next_mods_version() {
            // A handover or a server script was faster. Correct only its sender, which puts its change on top.
            p.send_mods(net, e);
            return;
        }
        e.nodes.insert(NODE_VEH_MODS, (version, data));
        self.script_in.push(ScriptIn::VehicleMods { net, mods });
        self.publish_mods(net);
    }

    pub(super) fn publish_mods(&mut self, net: u16) {
        let e = &self.entities[&net];
        if !e.nodes.contains_key(&NODE_VEH_MODS) {
            return;
        }
        // Owners are outside their own scope. Echo the accepted revision to them too.
        if let Some(owner) = self.players.get_mut(&e.owner) {
            owner.send_mods(net, e);
        }
        if let Some(seers) = self.seers.get(&net) {
            for id in seers {
                if let Some(p) = self.players.get_mut(id).filter(|p| p.sees.contains(&net)) {
                    p.send_mods(net, e);
                }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::Config;
    use vimp_proto::{Msg, VERSION};

    fn setup() -> (Core, u16, u16, u16) {
        let mut core = Core::new(Config::default());
        for port in [1, 2] {
            let hello = Msg::Hello { version: VERSION, name: format!("P{port}") };
            core.on_datagram(([127, 0, 0, 1], port).into(), &hello.encode(), 0);
        }
        let ids = core.player_ids();
        core.on_item(ids[0], Item::Claim { local: 1, kind: ENTITY_VEHICLE });
        let (&car, _) = core.entities.iter().find(|(_, e)| e.kind == ENTITY_VEHICLE).unwrap();
        (core, ids[0], ids[1], car)
    }

    fn hello() -> Item {
        Item::Blob { kind: blob::KIND_HELLO_VEH_MODS, more: false, data: vec![] }
    }

    fn mods(items: &[u32], emptied: &[u32]) -> VehMods {
        VehMods { items: items.to_vec(), emptied: emptied.to_vec() }
    }

    fn node(net: u16, version: u16, m: &VehMods) -> Item {
        Item::Node { net, node: NODE_VEH_MODS, version, data: m.encode().unwrap() }
    }

    fn collect(core: &mut Core, id: u16) -> Vec<Item> {
        core.players.get_mut(&id).unwrap().tx.due(core.now, 64).into_iter().filter_map(|m| match m {
            Msg::Rel { item: item @ Item::Node { node: NODE_VEH_MODS, .. }, .. }
            | Msg::Rel { item: item @ Item::Blob { kind: blob::KIND_HELLO_VEH_MODS, .. }, .. } => Some(item),
            _ => None,
        }).collect()
    }

    fn stored(core: &Core, net: u16) -> Option<(u16, VehMods)> {
        core.entities[&net].nodes.get(&NODE_VEH_MODS).map(|(v, d)| (*v, VehMods::read(d).unwrap()))
    }

    #[test]
    fn mods_need_a_negotiated_owner_a_vehicle_and_the_next_revision() {
        let (mut core, a, b, car) = setup();
        let first = mods(&[10, 11], &[7]);
        core.on_item(a, node(car, 1, &first));
        assert_eq!(stored(&core, car), None, "before the handshake");
        core.on_item(a, hello());
        core.on_item(b, hello());
        assert_eq!(collect(&mut core, a), [hello()]);
        core.on_item(a, node(a, 1, &first));
        core.on_item(b, node(car, 1, &first));
        core.on_item(a, node(car, 2, &first));
        core.on_item(a, Item::Node { net: car, node: NODE_VEH_MODS, version: 1, data: vec![9, 1] });
        assert_eq!(stored(&core, car), None);
        core.on_item(a, node(car, 1, &first));
        assert_eq!(stored(&core, car), Some((1, first.clone())));
        assert_eq!(collect(&mut core, a), [node(car, 1, &first)], "the owner gets the accepted revision");
        assert!(core.script_in.iter().any(|s| matches!(s, ScriptIn::VehicleMods { net, mods } if *net == car && *mods == first)));
        core.on_item(a, node(car, 1, &mods(&[12], &[])));
        assert_eq!(stored(&core, car), Some((1, first.clone())), "a stale revision");
        assert_eq!(collect(&mut core, a), [node(car, 1, &first)], "its sender is corrected");
    }

    #[test]
    fn a_server_script_replaces_the_list_and_the_owner_can_change_it_after() {
        let (mut core, a, _, car) = setup();
        assert!(!core.set_vehicle_mods(a, &mods(&[1], &[])), "a player");
        assert!(!core.set_vehicle_mods(car, &mods(&[1, 1], &[])), "a repeated item");
        assert!(core.set_vehicle_mods(car, &mods(&[1], &[])));
        core.on_item(a, hello());
        assert_eq!(collect(&mut core, a), [hello(), node(car, 1, &mods(&[1], &[]))]);
        assert!(core.set_vehicle_mods(car, &mods(&[1], &[])));
        assert!(collect(&mut core, a).is_empty(), "nothing new, nothing sent");
        core.on_item(a, node(car, 2, &mods(&[1, 2], &[])));
        assert_eq!(stored(&core, car), Some((2, mods(&[1, 2], &[]))));
        assert!(core.set_vehicle_mods(car, &mods(&[], &[])));
        assert_eq!(stored(&core, car), Some((3, mods(&[], &[]))));
    }

    #[test]
    fn a_new_owner_and_another_bucket_get_the_current_list() {
        let (mut core, a, b, car) = setup();
        core.on_item(b, hello());
        assert!(core.set_vehicle_mods(car, &mods(&[5], &[])));
        assert_eq!(collect(&mut core, b), [hello()], "out of its range");
        core.set_player_routing_bucket(a, 3);
        core.on_item(a, hello());
        assert_eq!(collect(&mut core, a), [hello()], "another bucket");
        core.set_entity_routing_bucket(car, 3);
        assert_eq!(collect(&mut core, a), [node(car, 1, &mods(&[5], &[]))]);
    }
}
