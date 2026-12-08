# Seat monitors of idle seats are not attached (2026-12-08)

## Goal

Windows "Disconnect this display" on a seat monitor must stick while the seat does not run
(gaming PC: both VG27As came back within seconds, `window_presenter`, no seat running).

## Done

- Branch `seat-monitor-idle` (worktree `target/wt-monitor-idle`), from main 9aeeccb.
- `seat_core::backend::display::TopologyPlan::idle` (serde default).
- `seat_display::topology::plan_topology_with(.., idle)`: idle seats' reserved targets are
  not attached; still reserved (taken out, named for the give-back).
- `binding.rs` `apply_topology` resolves `plan.idle` seats' keys to targets.
- `seat-service`: `Service::seat_runs`, `idle_seats`, `current_display_plan`;
  `apply_ownership` uses it; `run_start` calls `assign_outputs_at_start(seat)` before
  `bind_seat` (replaces `force_assign_outputs`, which only ran with the setting on).
- Tests: `topology::tests::idle_seat_targets_are_neither_attached_nor_detached`,
  `tests::seat_start_applies_topology_before_binding` (replaces
  `force_assign_reapplies_topology_at_seat_start`: the start now always applies the topology),
  `tests::seats_that_do_not_run_are_idle_in_the_display_plan`. MockDisplay records `plans`.
- Docs: journal line, `crates/seat-display/README.md`.

## Next

- Gates (clippy aarch64 + x86_64, cargo test of the touched crates, then workspace).
- DONE 23:02: gaming PC runs e9b0009 + b890584 service (hand-copied, see docs/local/README.md, revert steps there). Service up, no attach at start.
  e9b0009 (`target/wt-monitor-idle-e9b`), build x64 `pulsar-seat-service.exe`, back up the
  installed exe, stop service, copy, start.
- Maintainer test: seat off -> disconnect a VG27A in Settings -> stays out. Start that seat ->
  monitor attached before bind, picture on it. Stop seat -> monitor stays.
- After the test: commit on main, push only on the maintainer's go.
