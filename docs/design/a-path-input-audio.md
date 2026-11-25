# A path: input, audio and other redirections for provider-hosted local seats (design)

Status: **design only, 2026-11-25. Nothing implemented.** Builds on the A-path feasibility work
on branch `a-path-idd` (`git show a-path-idd:docs/design/a-path-idd.md`,
`git show a-path-idd:docs/progress/a-path-idd-feasibility.md`). Every claim not backed by a
Microsoft Learn page, our own code or a run we did is marked **HYPOTHESIS**.

## 1. Problem

Today a local seat is an RDP-loopback session: the seat host (`pulsar-seat-host`, console
session) runs our IronRDP client (`crates/seat-host/src/ironrdp.rs`, `crates/seat-rdp`) against
the termsrv listener, and RDP carries everything into the seat session:

| What | Today, over RDP | Code |
| --- | --- | --- |
| Keyboard, incl. Ctrl+Alt+Del | fast-path scan codes; `InputPacket::Sas` becomes the RDP Ctrl+Alt+Del sequence | `seat-input/src/convert.rs`, `seat-rdp/src/input.rs` |
| Mouse | fast-path absolute, relative (MS-RDPBCGR relative mouse) on `session_capture` seats, wheel, h-wheel, X buttons | `seat-host/src/ironrdp.rs` (`SeatInputSink::with_agent_pointer`) |
| Touch, pen | MS-RDPEI | `seat-rdp/src/input.rs` |
| Audio playback | RDPSND / AUDIO_PLAYBACK_DVC (MS-RDPEA) to the seat endpoint (`rdp_bridge`) | `seat-media/src/bridge.rs` |
| Microphone | AUDIO_INPUT (MS-RDPEAI) | `seat-host/src/ironrdp.rs` |
| Clipboard, drives, smart cards | cliprdr, rdpdr (policy-gated) | `seat-rdp/src/config.rs`, `channels/rdpdr` |
| Display layout | RDPEDISP | `seat-display` |

The A path moves a local seat's session to **our protocol provider** (`crates/seat-wrds`,
WinStation `PulsarSeat-Idd`) so the session gets our IddCx remote-role monitor (EDID, our modes
and refresh, later HDR). The VM proved logon, monitor arrival, Desktop Duplication and a
driver-set 120 Hz on Windows 11 Pro 26300 ARM64 (branch `a-path-idd`, round 2). But the
provider as written today is a non-RDP protocol: `GetInputHandles` returns null handles,
`CreateVirtualChannel` returns `E_NOTIMPL`, so the seat session has **no keyboard, mouse,
touch, pen, sound, microphone or clipboard**. This document decides how to get them back.

## 2. What the documentation offers (Microsoft Learn, read 2026-11-25)

1. **`IWRdsProtocolConnection::GetInputHandles`**
   (<https://learn.microsoft.com/en-us/windows/win32/api/wtsprotocol/nf-wtsprotocol-iwrdsprotocolconnection-getinputhandles>):
   the protocol hands TermService "the handle of the keyboard device. This is a handle to an
   I8042prt keyboard driver" and "the handle of the mouse device. This is a handle to a
   Mouclass driver"; the beep handle "is not used and must be set to NULL". So the documented
   input path of a protocol provider is: **the protocol owns keyboard / mouse class-style
   devices and the session's Win32 subsystem reads them**. Input that arrives that way is
   device input, not injected input. The page does not document the read contract
   (which IRPs / IOCTLs win32k sends to those handles).
2. **Keyboard and mouse class drivers**
   (<https://learn.microsoft.com/en-us/previous-versions/windows/hardware/hid/keyboard-and-mouse-class-drivers>):
   "The Microsoft Win32 subsystem opens all keyboard and mouse devices for its exclusive use"
   and opens Plug and Play ones when a `GUID_CLASS_KEYBOARD` / `GUID_CLASS_MOUSE` interface is
   enabled. Consequence: any device we expose with those interfaces is grabbed by the
   **console** session's input stack. There is **no documented way to bind a HID or class
   keyboard / mouse to a non-console session** other than the protocol's own handles (item 1).
   Absolute devices report 0..0xFFFF with `MOUSE_MOVE_ABSOLUTE` (+ `MOUSE_VIRTUAL_DESKTOP`).
3. **`IWRdsProtocolConnection::CreateVirtualChannel`**
   (<https://learn.microsoft.com/en-us/windows/win32/api/wtsprotocol/nf-wtsprotocol-iwrdsprotocolconnection-createvirtualchannel>):
   the protocol creates static or dynamic channels and returns a channel handle; the handle's
   I/O semantics are not documented. In-session channel servers open them with
   `WTSVirtualChannelOpen` (<https://learn.microsoft.com/en-us/windows/win32/termserv/virtual-channel-server-application>).
4. **`IWRdsProtocolConnection::QueryProperty`**
   (<https://learn.microsoft.com/en-us/windows/win32/api/wtsprotocol/nf-wtsprotocol-iwrdsprotocolconnection-queryproperty>):
   `WRDS_QUERY_AUDIOENUM_DLL` = "the name of the remote audio enumerator DLL" (string,
   `LocalAlloc`). Nothing documents what that enumerator needs from the protocol. Also
   `PROPERTY_DYNAMIC_TIME_ZONE_INFORMATION` (time-zone redirection) is answered by the protocol.
5. **All WRDS provider pages say "Minimum supported client: None supported"**, yet our VM run
   hosted a provider session on Windows 11 Pro 26300 without a termsrv wrapper. HYPOTHESIS:
   later client builds may refuse it. OpenStreamMultiSeat (MIT, `target/ref/OpenStreamMultiSeat/
   Native/RemoteIdd/GUIA.md`, 2026-10-27, x64 26100) saw the opposite: termsrv on a client
   edition did not load their provider until a termsrv wrapper was installed. The difference
   is unexplained (build, listener, or provider kind).
6. **`SendInput`** (<https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-sendinput>):
   subject to UIPI ("permitted to inject input only into applications that are at an equal
   or lesser integrity level"); failure by UIPI is silent.
   **`MOUSEINPUT`** (<https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-mouseinput>):
   "Relative mouse motion is subject to the effects of the mouse speed and the two-mouse
   threshold values"; X buttons, `HWHEEL`, `MOVE_NOCOALESCE`, `VIRTUALDESK` exist. The page
   describes the legacy threshold doubling, not the "Enhance pointer precision" curve:
   HYPOTHESIS that the modern curve applies to injected relative motion too.
   **`KBDLLHOOKSTRUCT`** (<https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-kbdllhookstruct>):
   injected events carry `LLKHF_INJECTED` (and `LLKHF_LOWER_IL_INJECTED` from a lower IL);
   the mouse hook has the same `LLMHF_INJECTED` flag. Any low-level hook (games, anti-cheat,
   macro blockers) can see and refuse injected input.
7. **`InjectSyntheticPointerInput`** (<https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-injectsyntheticpointerinput>,
   Windows 10 1809+): pen (1 contact) or touch (up to `MAX_TOUCH_COUNT`), coordinates on the
   virtual screen, device from `CreateSyntheticPointerDevice`.
8. **`SendSAS`** (<https://learn.microsoft.com/en-us/windows/win32/api/sas/nf-sas-sendsas>):
   needs a service (or a signed uiAccess app in a protected folder) **and** the policy
   "Disable or enable software Secure Attention Sequence" set to allow services; "a call to
   the SendSAS function by that service simulates a SAS on the session associated with the
   impersonated token". So a service can send SAS into a seat session by impersonating a
   token of that session.
9. **Virtual HID Framework** (<https://learn.microsoft.com/en-us/windows-hardware/drivers/hid/virtual-hid-framework--vhf->):
   "VHF supports a HID source driver only in kernel mode" (KMDF / WDM). A virtual HID
   keyboard / mouse still lands on the console (item 2), so VHF does not solve per-session
   routing for keyboards and mice.
10. **UMDF kernel-mode clients** (<https://learn.microsoft.com/en-us/windows-hardware/drivers/wdf/supporting-kernel-mode-clients-in-umdf-drivers>):
    a UMDF 2 driver can serve kernel callers (`UmdfKernelModeClientPolicy`), but not
    `IRP_MJ_INTERNAL_DEVICE_CONTROL` and only buffers without embedded pointers. HYPOTHESIS:
    enough for a class-style device that win32k reads with `IRP_MJ_READ` +
    `IOCTL_KEYBOARD_QUERY_*` / `IOCTL_MOUSE_QUERY_ATTRIBUTES`; the contract is undocumented.

## 3. A fourth option found in public source: the provider wraps Microsoft's RDP protocol

OpenStreamMultiSeat (MIT; read as public source, no code copied) solved the same "own IDD in a
loopback session" problem differently: its provider DLL **wraps the in-box RDP protocol
provider** (`rdpcorets`). It creates the Microsoft protocol manager by the CLSID it reads from
`RDP-Tcp\LoadableProtocol_Object`, wraps manager, listener and connection, delegates every
method (input handles, virtual channels, audio enumerator, credentials, licensing) to the
inner object, and answers only `IWRdsWddmIddProps(1)::GetHardwareId` / `OnDriverLoad` itself
for seat connections (from 127.x / ::1). Their log (GUIA.md section 8, 2026-10-27, x64, Windows
11 26100 with a termsrv wrapper) shows: rdpcorets **accepts** a session whose display is a
third-party remote IDD, the session ran at 1920x1080@120 on their driver, a Moonlight seat
streamed with 0 dropped frames, and the UAC secure desktop no longer turned the stream black.
Their pitfalls (all apply to us): `IDDCX_TRANSMISSION_TYPE_NETWORK_OTHER` refused by 26100
IddCx (use `OTHER`), `OnDriverLoad` passes a device **interface path**, not an instance id,
and is not always called, a failing `OnDriverLoad` closes the session (`SetErrorInfo` 0x12),
a failed device start closes it with 0x11.

For us this means: the seat host keeps its IronRDP loopback client, **all of section 1's
table keeps working through RDP**, and only the display changes. Their seat sessions were
remote seats with input from Sunshine; that RDP input, RDPSND and AUDIO_INPUT still flow
when the display is a third-party IDD is HYPOTHESIS (likely: the input stack and the
channels do not depend on the IDD).

Rule check (docs/agents/rules.md): no driver, no kernel memory, no termsrv patch, no code
injected into a system process. The DLL is loaded by TermService through the documented
`LoadableProtocol_Object` mechanism, exactly as `pulsar-seat-wrds.dll` already is. What is
undocumented is the in-box class's behaviour when it is aggregated by a wrapper. This is a
**maintainer decision** (section 9, D1).

## 4. Input options

| | (a) Provider-owned class devices (`GetInputHandles`) | (b) In-session injector (`SendInput` / `InjectSyntheticPointerInput` / `SendSAS`) | (c) Per-seat HID routing | (d) Provider wraps rdpcorets (RDP input as today) |
| --- | --- | --- | --- | --- |
| Looks like a real device to the session | yes (documented model, item 1) | no: `LLKHF_INJECTED` / `LLMHF_INJECTED`; HYPOTHESIS: raw input `hDevice` = NULL | n/a | same as today's RDP seats: RDP's own session input devices. HYPOTHESIS: not flagged injected |
| Secure desktop (lock, UAC, Ctrl+Alt+Del screen) | yes, HYPOTHESIS (device input follows the input desktop) | only from a **SYSTEM** process in the seat session that follows `OpenInputDesktop` / `SetThreadDesktop` (the user-token agent cannot open Winlogon's desktop) | n/a | yes (works on loopback seats today) |
| UIPI / elevated windows | not affected (device input) | SYSTEM injector passes UIPI; a user-token one cannot type into elevated windows | n/a | not affected |
| SAS | HYPOTHESIS: win32k raises SAS for Ctrl+Alt+Del from a session keyboard as for RDP | `SendSAS(FALSE)` from the service impersonating a seat-session token; needs the software-SAS policy (system change, journaled, opt-in) | n/a | as today (`InputPacket::Sas`) |
| Pointer ballistics | yes (relative `MOUSE_INPUT_DATA` gets the user's speed / EPP in win32k, as for any mouse) | thresholds / speed documented (item 6); EPP curve HYPOTHESIS | n/a | as today; whether RDP relative mouse gets EPP is the open overshoot question (journal 2026-11-25) |
| Touch / pen | no class device for them; needs (b) or RDPEI | `InjectSyntheticPointerInput` | console only | MS-RDPEI as today |
| Anti-cheat | best | worst (injected flag, missing device handle) | n/a | same as today |
| Cost | a driver (KMDF, or UMDF with kernel clients = HYPOTHESIS) that emulates the undocumented win32k read contract; driver signing (ARM64 needs Microsoft) | an elevated in-session process, policy change for SAS | not possible within the rules for keyboard / mouse: Windows has no per-session HID binding, and VHF devices land on the console | inner CLSID read-only from the registry; a second RDP listener |

Option (c) is not available: item 2 says the console's Win32 subsystem opens every keyboard
and mouse class device exclusively, and nothing documented assigns one to another session.
Doing it anyway would mean patching win32k / termsrv behaviour, which the rules forbid. The
only "real device in that session" path is (a) or RDP's own devices via (d).

**Gamepads** are unaffected by every option: games open HID / XInput / WGI devices directly,
and the existing G5 node-ACL pass-through stays (architecture.md "Physical pad pass-through").
HYPOTHESIS: WGI in a provider session behaves as in an RDP session (it already works there).

### Recommendation: input

1. **Primary: (d).** The seat-wrds provider gains a second mode, `inner = rdp`: it wraps the
   in-box RDP protocol for the seat's listener and keeps our `GetHardwareId` /
   `OnDriverLoad`. The seat host connects as today (IronRDP, CredSSP, relative mouse, RDPEI,
   SAS). No new input code; secure desktop and SAS behave as on loopback seats today.
2. **Fallback for a provider without RDP (`inner = none`, today's provider): (b)** with a
   SYSTEM injector in the seat session (same launcher as the agent, SYSTEM token, pipe ACL
   SYSTEM + PID check) fed by the seat host's existing `InputPacket` stream; `SendSAS` from
   the service. Marked experimental and anti-cheat-unfriendly in the manager.
3. **Research only: (a).** Worth a VM probe after (d) works if the maintainer wants an
   rdpcorets-free path with real-device semantics. Not planned for a release: undocumented
   read contract and a kernel driver to sign.

## 5. Audio options

The I3 problem (gaming PC round 4) is in the seat host's endpoint open, not in the session:
the host opens the seat's render endpoint in the **console user's** session 1 as another user
and gets access denied; a throwaway probe opened it fine in session 0 with the same token.
Fix direction (already noted): a session-0 render helper. That fix is needed by **every**
option below that plays on the physical endpoint from outside the seat session.

| | A1: RDP audio via (d) | A2: own channel end of RDPSND in a non-RDP provider | A3: in-session loopback agent | A4: seat session plays on the physical endpoint itself |
| --- | --- | --- | --- | --- |
| Session sees | "Remote Audio" (rdpendp), as today | "Remote Audio", HYPOTHESIS | whatever endpoint the session has | the physical endpoints, HYPOTHESIS |
| Playback path | RDPSND / AUDIO_PLAYBACK_DVC -> seat host bridge -> seat endpoint (today's `rdp_bridge`) | provider answers `WRDS_QUERY_AUDIOENUM_DLL` = `rdpendp.dll` and `CreateVirtualChannel("rdpsnd")` with a handle to our pipe; we speak the MS-RDPEA client side | agent: WASAPI loopback of the session's default render endpoint -> pipe -> session-0 render helper -> seat endpoint | apps render straight to the seat endpoint |
| Microphone | AUDIO_INPUT as today | needs drdynvc + AUDIO_INPUT client side over our channel handle | none unless the session has a capture endpoint | direct, HYPOTHESIS |
| Isolation between seats | per session (Remote Audio) | per session | per session if the session has its own endpoint | **none**: the default endpoint is machine-wide (HYPOTHESIS), per-app routing has no documented API |
| New code | none (plus the I3 / I2 fixes) | large, undocumented channel-handle semantics | medium | none, but unusable for isolation |
| Latency | today's bridge: jitter target + WASAPI | same as A1 | capture period (10 ms) + pipe + jitter target + render | lowest |

### Recommendation: audio

- **With (d): A1.** Keep `rdp_bridge`; fix I3 (session-0 render helper owned by the service,
  PCM from the seat host over a pipe) and I2 (formats only on the first logon per boot) on
  the loopback path first, then they apply unchanged to the A path.
- **Without RDP (`inner = none`): A3** if a probe shows the provider session gets any render
  endpoint (it may get none when the protocol names no enumerator), else A2 as a research
  item. A4 is rejected: it cannot keep seats apart.
- **Budget** (A1 and A3): end-to-end <= 60 ms (capture / channel 10-20 ms, jitter target
  20-30 ms, WASAPI shared render 10-20 ms); glitches: < 1 underrun per 10 min at steady
  state, drift handled by the existing `JitterConfig { drift: true }`. Measure with a click
  track: QPC at the source (session) and at the render helper's `GetBuffer`.

## 6. Other redirections and session differences

| Redirection | Needed by a local seat? | (d) | `inner = none` |
| --- | --- | --- | --- |
| Clipboard (cliprdr) | no: a local seat's clipboard is its own session's; cross-seat clipboard is not a feature | available, keep off by default as today | absent |
| Drives (rdpdr) | no: drive access is handled by `session_drive_letters` / the drive broker | as today | absent (the broker does not need RDP) |
| Smart cards (rdpdr) | rare; HYPOTHESIS: a provider session without rdpdr sees the physical readers | as today | readers visible to every seat, HYPOTHESIS |
| Printers, ports, camera (RDPECAM), USB redirection, location | no | not used | absent |
| Time zone | yes, trivially | inner RDP | provider answers `PROPERTY_DYNAMIC_TIME_ZONE_INFORMATION` (or nothing: the session uses the system zone) |
| Keyboard layout / IME at logon | yes | client sends it as today | user profile only, HYPOTHESIS fine |
| Display layout (RDPEDISP) | replaced | our driver modes via `REQUEST_MODE` | same |
| Keyboard LEDs | nice to have | as today (not done) | not done |

Both A-path variants keep `SM_REMOTESESSION` / `WTSIsRemoteSession` true (HYPOTHESIS), so
software that refuses remote sessions behaves as on loopback seats today. The display
settings page is read-only in such sessions (feasibility round 2).

**Secure desktop picture.** Today a `session_capture` seat falls back to the RDP picture on
the lock screen / UAC (the user-token agent cannot duplicate the secure desktop). On the A
path RDP has no picture of our monitor. The seat host must then read the remote role's own
frame ring (the driver already writes it; HYPOTHESIS: it carries secure-desktop frames since
DWM composes them onto our monitor, as OSMS reported for UAC). This is a display item but a
precondition for usable SAS / UAC input, so it is in phase 2 below.

## 7. Coexistence with today's RDP path

- **Config (per local seat, additive, absent = default):** `local.session_path`:
  `rdp_loopback` (default, today), `idd_rdp` (A path, provider wraps RDP: section 3/4/5
  recommendations), `idd_native` (A path, provider without RDP: injector + A3; experimental,
  hidden behind an advanced switch). Implies `frame_source = session_capture` plus the IDD
  frame ring; `rdp_decode` is not offered on idd paths.
- **Plan (service):** an idd path is chosen only when all hold: product enabled; seat-idd
  remote role installed and loadable (signed or test-signing on); provider registered and
  said hello; for `idd_rdp`, the inner protocol resolved (CLSID read from
  `RDP-Tcp\LoadableProtocol_Object`, `InprocServer32` is `%SystemRoot%\System32\rdpcorets.dll`,
  Microsoft-signed; RDP-Tcp itself is never written); the termsrv wrapper reports multi-session
  for the console + N seats. Otherwise the seat starts on `rdp_loopback` with notice
  `session_path_fallback {from, reason}` (pattern of today's `display_fallback`).
- **Runtime fallback:** any failure before the seat is `active` on the idd path (listener
  refused, logon prompt "Another user is signed in", IDD not loaded within 15 s, `SetErrorInfo`
  0x11 / 0x12, no first frame within 10 s, no input heartbeat from the agent after the first
  routed key / move within 5 s) logs the seat off and restarts it on `rdp_loopback` once per
  boot; the reason sticks until the config changes or the service restarts.
- **Listener:** `idd_rdp` uses the seat-wrds WinStation with its own loopback TCP port (bound
  so only 127.0.0.0/8 reaches it, no firewall allow rule); the seat host connects there
  instead of RDP-Tcp. HYPOTHESIS: a client edition starts a second RDP-protocol listener (the
  VM started our non-RDP one; OSMS assumed it does not and used RDP-Tcp).
- **Log lines (English, no secrets, no scan codes):**
  - service: `session_path seat=N chosen=idd_rdp` / `session_path seat=N fallback from=idd_rdp to=rdp_loopback reason=<code>`;
  - provider: `wrds conn N: inner rdp {clsid} ok|failed 0x..`, `wrds conn N: input handles from inner: kbd=set mouse=set`, `wrds conn N: channel <name> static=<b> -> inner`, `wrds conn N: SetErrorInfo 0x..`;
  - host: `input path: rdp|inject`, existing `input-trace` stages plus `inject_out` for `idd_native`, `audio path: rdp_bridge|loopback_agent`, `audio formats ...` as today;
  - agent / injector: `injector desktop=<Default|Winlogon> sent=<n> blocked=<n>` once a second while input flows.
- **Status / manager:** seat fact `session_path` (+ fallback reason), en / tr strings. This is
  UI-visible: hand it to the design flow before building it.

## 8. Phased plan

VM = Hyper-V ARM64 guest `PulsarSeatTest-arm64` (Windows 11 Pro 26300, no GPU, one synthetic
keyboard / mouse, no audio device, no USB pass-through, no termsrv wrapper). Gaming PC = x64,
real GPU, two monitors, USB keyboards / mice, the operator's termsrv wrapper; needs a signed
seat-idd (SignPath pending for x64; ARM64 release signatures need Microsoft) or the
maintainer's go for test-signing.

**Phase 0: probe `idd_rdp` (VM, TEST ONLY feature, branch).**
1. seat-wrds `inner = rdp` mode behind a probe feature: resolve the inner CLSID read-only,
   wrap manager / listener / connection, delegate all, own only `GetHardwareId` /
   `OnDriverLoad` (interface path -> instance id; never fail the connection from it).
2. WinStation `PulsarSeat-Idd` with a loopback port; IronRDP seat host connects to it.
3. Check in the VM (console disconnected first, as in round 1):
   logon; our IDD active; Desktop Duplication frames; the synthetic keyboard / mouse
   reach the session through the seat host (in-session probe logs `WM_INPUT` device handle and
   LL-hook injected flags: expect not injected); Ctrl+Alt+Del -> SAS screen; typing on the lock
   screen and a UAC prompt; relative mouse with the seat user's pointer speed (compare
   distances at two speed settings); RDPEI touch and pen (synthetic, from the host);
   "Remote Audio" endpoint present in the session and `audio formats` at the host (the host
   writes PCM to a WAV / null sink: no device needed); AUDIO_INPUT with a generated tone.
   Exit: all pass, or a clear failing item.
   **Cannot be checked in the VM:** physical endpoint playback, latency / glitches on real
   audio hardware, several real keyboards / mice, `winusb_capture`, GPU frame rates, anti-cheat,
   gamepads, multi-session next to a console user (needs the wrapper).

**Phase 1: plumbing (VM, main, off by default).** `local.session_path` in the config
(`seat_core::config`, additive), plan + fallback + notices in the service, provider mode
selected per listener connection, seat host: no wait for RDP frames on idd paths, logs of
section 7, unit tests with fakes (plan decisions, fallback reasons, CLSID resolution refusals).
Manager toggle only after the design hand-off.

**Phase 2: secure desktop picture + I3 (VM for the picture, gaming PC for audio).** Seat host
reads the remote role's frame ring when capture is not live (lock / UAC); session-0 render
helper for I3 (helps loopback seats too). VM: lock screen and UAC visible and usable.

**Phase 3: `idd_native` probes (VM, only if D1 is "no" or as research).** SYSTEM injector:
`SendInput` on Default and Winlogon desktops, UIPI into an elevated window, `SendSAS` with an
impersonated seat token (policy set in the VM only), `InjectSyntheticPointerInput` touch / pen;
audio probe: which render / capture endpoints a provider session lists (VM: expect none
or Remote Audio only; physical endpoints need the gaming PC).

**Phase 4: gaming PC (signed or test-signed seat-idd, maintainer go).** Two `idd_rdp` seats
next to the console user under the termsrv wrapper; USB keyboards / mice via `winusb_capture`;
pointer feel vs `rdp_loopback` (the overshoot question); games with anti-cheat; G5 pads;
audio latency / glitch budget on the seats' own endpoints; 144 Hz on the VG27A; fallback
drills (unregister provider, kill IDD, remove wrapper).

**Phase 5: decide the default** per kind of PC from phase 4 results.

## 9. Open decisions for the maintainer

- **D1.** May seat-wrds wrap Microsoft's in-box RDP protocol (`rdpcorets`, CLSID read-only
  from `RDP-Tcp\LoadableProtocol_Object`)? It is not a patch and not an injection, but it
  relies on undocumented behaviour of the in-box class under a wrapper. Without it, the A path
  needs injected input (anti-cheat risk) and new audio code.
- **D2.** Own loopback listener (recommended; RDP-Tcp stays untouched as the seat-wrds README
  promises) or the provider on RDP-Tcp as OSMS does (works where a client edition starts only
  RDP-Tcp; touches the operator's RDP).
- **D3.** For `idd_native`: allow a SYSTEM process in seat sessions (wider attack surface) and
  the software-SAS policy as a journaled opt-in?
- **D4.** Keep option (a) (own keyboard / mouse class-style driver, KMDF signing incl. ARM64
  WHQL) as research only, or drop it?
- **D5.** Gaming PC: test-signing for phase 4, or wait for the SignPath-signed x64 seat-idd?
- **D6.** Config name and values (`local.session_path`: `rdp_loopback` / `idd_rdp` /
  `idd_native`) and whether `idd_native` is exposed in the manager at all.
- **D7.** Phase 2's secure-desktop picture from the driver's frame ring in the same milestone
  (needed for lock / UAC on the A path)?
