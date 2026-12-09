# UI changes waiting for Claude Design

The manager UI is designed in Claude Design. This list holds functional changes that are already written into `manager-functional-spec.md` (or will be on merge) but have NOT been sent to Claude Design yet. Remove an item once its design is handed back and implemented.

| Added | Change | Where | Status |
|---|---|---|---|
| 2026-11-25 | HID pass-through: hid devices split into "game device", "vendor device (explicit one-seat assignment only)" and "not given to a seat"; per-device "given to seat N / shared" needs a new service status field (open). | branch `hid-passthrough` (b0b9837), new section in `manager-functional-spec.md` | Maintainer: send later. Not merged yet. |
| 2026-11-25 | A path session path (D6): per local seat toggle `local.session_path` with two visible values `rdp_loopback` (default) / `idd_rdp` (`idd_native` hidden); copy for the notice `session_path_fallback` (detail `{from, reason}`, reasons in `seat-service` `session_path`) and the validation warnings `session_path_ignored`, `session_path_unavailable`, `session_path_frame_source`. Service side only; no UI built. | branch `apath-session-path` (config, service, seat-wrds); `manager-functional-spec.md` to be updated when the UI is built | Not sent to Claude Design. |
