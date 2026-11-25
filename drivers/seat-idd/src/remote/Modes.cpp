// SPDX-License-Identifier: GPL-3.0-only
//
// Mode rules on the driver side (mirror of crates/seat-display/src/remote/modes.rs for what the
// driver applies: super-sampling, scale) and the remote display-config update.
// Built unsigned (WDK 10.0.28000), untested, never loaded.

#include "Driver.h"

namespace pulsar {

static const UINT kScaleSteps[] = {100, 125, 150, 175, 200, 225, 250, 300, 350, 400, 450, 500};

static UINT Clamp(UINT v, UINT lo, UINT hi) { return v < lo ? lo : (v > hi ? hi : v); }

static UINT DynamicScale(UINT height)
{
    UINT pct = Clamp((height * 100u + 540u) / 1080u, 100u, 500u);
    UINT best = kScaleSteps[0];
    for (UINT s : kScaleSteps) {
        UINT d = s > pct ? s - pct : pct - s;
        UINT bd = best > pct ? best - pct : pct - best;
        if (d < bd) best = s;
    }
    return best;
}

// Caller holds m_lock or works on copies only.
ModeState AdapterContext::ComputeMode(UINT w, UINT h, UINT hz, bool wantHdr) const
{
    ModeState m;
    m.width = w ? w : kDefaultWidth;
    m.height = h ? h : kDefaultHeight;
    m.hz = Clamp(hz ? hz : kDefaultHz, kMinHz, kMaxHz);
    UINT ss = Clamp(m_seat.superSamplingPercent, 100u, 500u);
    m.renderWidth = static_cast<UINT>(static_cast<uint64_t>(m.width) * ss / 100u);
    m.renderHeight = static_cast<UINT>(static_cast<uint64_t>(m.height) * ss / 100u);
    m.scalePercent = m_seat.scaleStatic ? Clamp(m_seat.scalePercent, 100u, 500u) : DynamicScale(m.height);
    m.hdr = wantHdr && m_seat.hdrAllowed && m_has110;
    return m;
}

// One progressive target mode at the render size, no blanking (active = total).
static void FillSignal(DISPLAYCONFIG_VIDEO_SIGNAL_INFO& s, UINT w, UINT h, UINT hz)
{
    s = {};
    s.totalSize.cx = s.activeSize.cx = w;
    s.totalSize.cy = s.activeSize.cy = h;
    s.vSyncFreq.Numerator = hz;
    s.vSyncFreq.Denominator = 1;
    s.hSyncFreq.Numerator = hz * h;
    s.hSyncFreq.Denominator = 1;
    s.pixelRate = static_cast<UINT64>(w) * h * hz;
    s.scanLineOrdering = DISPLAYCONFIG_SCANLINE_ORDERING_PROGRESSIVE;
    s.AdditionalSignalInfo.vSyncFreqDivider = 1;
    // D3DKMDT_VSS_OTHER, as the local role. Without it IddCxMonitorArrival failed with
    // STATUS_INVALID_PARAMETER in a provider-hosted session (test VM 2026-11-25).
    s.AdditionalSignalInfo.videoStandard = 255;
}

// Caller holds m_lock. The SET_TARGET_MODES list, then the current mode and extra (a mode
// about to be applied) when they are not in it yet. Never empty once a mode exists.
std::vector<TargetMode> AdapterContext::TargetModesLocked(const ModeState* extra) const
{
    std::vector<TargetMode> v = m_targetModes;
    auto add = [&v](const ModeState& m) {
        if (m.renderWidth == 0 || m.renderHeight == 0 || m.hz == 0) return;
        TargetMode t{m.renderWidth, m.renderHeight, m.hz};
        for (const auto& x : v) {
            if (x == t) return;
        }
        v.push_back(t);
    };
    add(m_mode);
    if (m_pendingModeRequest) add(m_pendingMode);
    if (extra) add(*extra);
    return v;
}

static void FillMode1(IDDCX_TARGET_MODE& mode, const TargetMode& t)
{
    mode = {};
    mode.Size = sizeof(IDDCX_TARGET_MODE);
    FillSignal(mode.TargetVideoSignalInfo.targetVideoSignalInfo, t.width, t.height, t.hz);
    mode.RequiredBandwidth = mode.TargetVideoSignalInfo.targetVideoSignalInfo.pixelRate;
}

UINT AdapterContext::FillTargetModes(IDDCX_TARGET_MODE* modes, UINT capacity) const
{
    std::lock_guard<std::mutex> g(m_lock);
    const auto list = TargetModesLocked(nullptr);
    if (modes && capacity >= list.size()) {
        for (size_t i = 0; i < list.size(); ++i) FillMode1(modes[i], list[i]);
    }
    return static_cast<UINT>(list.size());
}

static void FillMode2(IDDCX_TARGET_MODE2& mode, UINT w, UINT h, UINT hz, bool tenBit)
{
    mode = {};
    mode.Size = sizeof(IDDCX_TARGET_MODE2);
    FillSignal(mode.TargetVideoSignalInfo.targetVideoSignalInfo, w, h, hz);
    mode.RequiredBandwidth = mode.TargetVideoSignalInfo.targetVideoSignalInfo.pixelRate;
    // 8-bit for SDR, 8 + 10-bit when HDR is possible (spec 40 §4.3).
    mode.BitsPerComponent.Rgb = tenBit ? static_cast<IDDCX_BITS_PER_COMPONENT>(IDDCX_BITS_PER_COMPONENT_8 | IDDCX_BITS_PER_COMPONENT_10)
                                       : IDDCX_BITS_PER_COMPONENT_8;
}

UINT AdapterContext::FillTargetModes2(IDDCX_TARGET_MODE2* modes, UINT capacity) const
{
    std::lock_guard<std::mutex> g(m_lock);
    const auto list = TargetModesLocked(nullptr);
    if (modes && capacity >= list.size()) {
        const bool tenBit = m_seat.hdrAllowed && m_has110;
        for (size_t i = 0; i < list.size(); ++i) FillMode2(modes[i], list[i].width, list[i].height, list[i].hz, tenBit);
    }
    return static_cast<UINT>(list.size());
}

// Tells the OS the monitor's current target-mode list (TargetModesLocked plus extra).
// Caller holds m_control (m_monitor), not m_lock.
NTSTATUS AdapterContext::UpdateTargetModes(const ModeState* extra)
{
    if (!m_monitor) {
        return STATUS_DEVICE_NOT_READY;
    }
    std::vector<TargetMode> list;
    bool tenBit;
    {
        std::lock_guard<std::mutex> g(m_lock);
        list = TargetModesLocked(extra);
        tenBit = m_seat.hdrAllowed && m_has110;
    }
    if (list.empty()) {
        return STATUS_SUCCESS; // nothing to report yet (no mode at all)
    }
    if (m_has110) {
        std::vector<IDDCX_TARGET_MODE2> modes(list.size());
        for (size_t i = 0; i < list.size(); ++i) FillMode2(modes[i], list[i].width, list[i].height, list[i].hz, tenBit);
        IDARG_IN_UPDATEMODES2 um{};
        um.Reason = IDDCX_UPDATE_REASON_OTHER;
        um.TargetModeCount = static_cast<UINT>(modes.size());
        um.pTargetModes = modes.data();
        return IddCxMonitorUpdateModes2(m_monitor, &um);
    }
    std::vector<IDDCX_TARGET_MODE> modes(list.size());
    for (size_t i = 0; i < list.size(); ++i) FillMode1(modes[i], list[i]);
    IDARG_IN_UPDATEMODES um{};
    um.Reason = IDDCX_UPDATE_REASON_OTHER;
    um.TargetModeCount = static_cast<UINT>(modes.size());
    um.pTargetModes = modes.data();
    return IddCxMonitorUpdateModes(m_monitor, &um);
}

static UINT Cie10(UINT x10000) { return x10000 * 1024u / 10000u; } // truncated (spec 40 §8.2)

// Updates the single target mode and asks the OS (remote display-config update) to
// switch the session to it, with scale, colorimetry and SDR white level (spec 40 §4.4,
// §8.4). The OS answers through EvtIddCxAdapterCommitModes(2), possibly synchronously.
// Caller holds m_control (m_monitor), not m_lock / m_lifecycle.
NTSTATUS AdapterContext::ApplyMode(const ModeState& m)
{
    if (!m_monitor) {
        return STATUS_DEVICE_NOT_READY;
    }
    if (m_has110) {
        SeatConfig seat;
        {
            std::lock_guard<std::mutex> g(m_lock);
            seat = m_seat;
        }
        // The target list (SET_TARGET_MODES plus current, pending and this mode) first.
        NTSTATUS st = UpdateTargetModes(&m);
        if (!NT_SUCCESS(st)) return st;

        IDDCX_DISPLAYCONFIGPATH2 path{};
        path.Size = sizeof(path);
        path.MonitorObject = m_monitor;
        path.Flags = static_cast<IDDCX_DISPLAYCONFIGPATH2_FLAGS>(IDDCX_DISPLAYCONFIGPATH2_FLAGS_MODE_VALID |
                                                                 IDDCX_DISPLAYCONFIGPATH2_FLAGS_MONITOR_SCALE_FACTOR_VALID);
        path.Mode.Resolution.cx = m.renderWidth;
        path.Mode.Resolution.cy = m.renderHeight;
        path.Mode.Rotation = DISPLAYCONFIG_ROTATION_IDENTITY;
        path.Mode.RefreshRate.Numerator = m.hz;
        path.Mode.RefreshRate.Denominator = 1;
        path.Mode.VSyncFreqDivider = 1;
        path.Mode.MonitorColorMode = m.hdr ? IDDCX_DISPLAYCONFIG_MONITOR_COLORMODE_HDR10   // checked against iddcx.h 1.10
                                           : IDDCX_DISPLAYCONFIG_MONITOR_COLORMODE_SDR;
        path.MonitorScaleFactor = m.scalePercent;
        // The first update of a path whose monitor has no EDID must carry the physical size
        // (IddCxAdapterDisplayConfigUpdate2 remarks; without it the call fails with
        // STATUS_INVALID_PARAMETER). It cannot change later, so it is sent once: 96 DPI from
        // the render size.
        if (m_monitorNoEdid && !m_physicalSizeSent) {
            path.Flags = static_cast<IDDCX_DISPLAYCONFIGPATH2_FLAGS>(path.Flags | IDDCX_DISPLAYCONFIGPATH2_FLAGS_MONITOR_PHYSICAL_SIZE_VALID);
            path.MonitorPhysicalSize.cx = static_cast<UINT32>((static_cast<uint64_t>(m.renderWidth) * 254u + 480u) / 960u);
            path.MonitorPhysicalSize.cy = static_cast<UINT32>((static_cast<uint64_t>(m.renderHeight) * 254u + 480u) / 960u);
        }
        if (m.hdr) {
            // A remote driver that declares FP16 supplies colorimetry and SDR white level.
            path.Flags = static_cast<IDDCX_DISPLAYCONFIGPATH2_FLAGS>(path.Flags | IDDCX_DISPLAYCONFIGPATH2_FLAGS_MONITOR_COLORIMETRY_VALID |
                                                                     IDDCX_DISPLAYCONFIGPATH2_FLAGS_MONITOR_SDRWHITELEVEL_VALID);
            auto& c = path.MonitorColorimetry;
            // 10-bit CIE values (x * 1024), Rec. 2020 primaries, D65 white.
            c.RedPoint = {static_cast<UINT32>(Cie10(7080)), static_cast<UINT32>(Cie10(2920))};
            c.GreenPoint = {static_cast<UINT32>(Cie10(1700)), static_cast<UINT32>(Cie10(7970))};
            c.BluePoint = {static_cast<UINT32>(Cie10(1310)), static_cast<UINT32>(Cie10(460))};
            c.WhitePoint = {static_cast<UINT32>(Cie10(3127)), static_cast<UINT32>(Cie10(3290))};
            c.MinLuminance = seat.minLuminanceX10000;
            c.MaxLuminance = seat.maxLuminanceNits * 10000;
            c.MaxFullFrameLuminance = seat.maxFullFrameNits * 10000;
            c.BitsPerComponent.Rgb = static_cast<IDDCX_BITS_PER_COMPONENT>(IDDCX_BITS_PER_COMPONENT_8 | IDDCX_BITS_PER_COMPONENT_10);
            c.Flags = static_cast<IDDCX_DISPLAYCONFIG_MONITOR_COLORIMETRY_FLAGS>(IDDCX_DISPLAYCONFIG_MONITOR_COLORIMETRY_FLAGS_BT2020RGB |
                                                                                 IDDCX_DISPLAYCONFIG_MONITOR_COLORIMETRY_FLAGS_ST2084);
            path.MonitorSdrWhiteLevel = seat.sdrWhiteNits;
        }
        IDARG_IN_ADAPTERDISPLAYCONFIGUPDATE2 up{};
        up.PathCount = 1;
        up.pPaths = &path;
        st = IddCxAdapterDisplayConfigUpdate2(m_adapter, &up);
        if (NT_SUCCESS(st) && (path.Flags & IDDCX_DISPLAYCONFIGPATH2_FLAGS_MONITOR_PHYSICAL_SIZE_VALID)) {
            m_physicalSizeSent = true;
        }
        return st;
    }

    // Down-level (no 1.10): SDR only.
    NTSTATUS st = UpdateTargetModes(&m);
    if (!NT_SUCCESS(st)) return st;
    IDDCX_DISPLAYCONFIGPATH path{};
    path.Size = sizeof(path);
    path.MonitorObject = m_monitor;
    path.Resolution.cx = m.renderWidth;
    path.Resolution.cy = m.renderHeight;
    path.Rotation = DISPLAYCONFIG_ROTATION_IDENTITY;
    path.RefreshRate.Numerator = m.hz;
    path.RefreshRate.Denominator = 1;
    path.VSyncFreqDivider = 1;
    path.MonitorScaleFactor = m.scalePercent;
    IDARG_IN_ADAPTERDISPLAYCONFIGUPDATE up{};
    up.PathCount = 1;
    up.pPaths = &path;
    return IddCxAdapterDisplayConfigUpdate(m_adapter, &up);
}

} // namespace pulsar
