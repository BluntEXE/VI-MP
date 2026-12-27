// Exactly one consumer (the host tick or the desired script turn) accounts for each dt.
const PATIENCE: u32 = 300;
pub(super) struct Scheduler {
    pending: Option<(f64, bool)>,
    missed: u32,
}
impl Scheduler {
    pub(super) const fn new() -> Self { Self { pending: None, missed: 0 } }
    pub(super) fn frame(&mut self, dt: f64, ready: bool, defer: bool) -> Option<(f64, bool)> {
        let total = self.pending.take().map_or(0.0, |(d, _)| d) + dt;
        if !defer || self.missed >= PATIENCE {
            if !defer { self.missed = 0; }
            return Some((total, ready));
        }
        self.missed += 1;
        self.pending = Some((total, ready));
        None
    }
    pub(super) fn turn(&mut self) -> Option<(f64, bool)> {
        self.missed = 0;
        self.pending.take()
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn missed_turn_and_late_callback_never_double_count() {
        let mut s = Scheduler::new();
        for _ in 0..PATIENCE { assert_eq!(s.frame(2., false, true), None); }
        assert_eq!(s.frame(3., true, true), Some((603., true)));
        assert_eq!(s.frame(4., true, true), Some((4., true)));
        assert_eq!(s.turn(), None);
        assert_eq!(s.frame(1., false, true), None);
        assert_eq!(s.turn(), Some((1., false)));
        assert_eq!(s.turn(), None);
    }
    #[test]
    fn missing_observer_or_thread_change_dispatches_immediately() {
        let mut s = Scheduler::new();
        assert_eq!(s.frame(3., true, false), Some((3., true)));
        assert_eq!(s.frame(1., true, true), None);
        assert_eq!(s.frame(4., false, false), Some((5., false)));
        assert_eq!(s.turn(), None);
    }
}
