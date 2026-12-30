#include "ld/core/capabilities.h"

namespace ld::core {

Capabilities ResolveCapabilities(const ProbeFacts& f) {
  Capabilities c;
  std::string reason;

  // Material: only Win11 22621+ has the documented system backdrop API.
  const bool acrylicEligible = f.osBuild >= kAcrylicMinBuild &&
                               f.transparencyEnabled && !f.highContrast;
  if (acrylicEligible) {
    c.backdrop = BackdropKind::SystemAcrylic;
    c.shape = ShapeKind::DwmRounded;
    c.useVariableFont = true;
  } else if (!f.transparencyEnabled || f.highContrast) {
    c.backdrop = BackdropKind::OpaqueSystemColor;
    c.shape = ShapeKind::SystemDefault;
    reason = "transparency/contrast: opaque system-color panel";
  } else {
    c.backdrop = BackdropKind::LayeredSolidAlpha;
    c.shape = ShapeKind::D2dSelfDrawn;
    reason = "no documented backdrop API on this build: alpha solid panel";
  }

  // Desktop probe: fail closed into read-only / disabled without a popup.
  if (f.managedPolicyRestricted || !f.sameNativeArchitecture ||
      !f.desktopListViewFound) {
    c.desktopProbe = DesktopProbeKind::Disabled;
    c.safeMode = true;
    reason += (reason.empty() ? "" : "; ");
    reason += "probe failed: no interception (safe mode)";
  } else if (!f.journalWritable) {
    c.desktopProbe = DesktopProbeKind::ReadOnly;
    c.safeMode = true;
    reason += (reason.empty() ? "" : "; ");
    reason += "journal not writable: read-only safe mode";
  } else {
    c.desktopProbe = DesktopProbeKind::Full;
  }

  c.animation = f.animationsEnabled ? AnimationKind::GpuComposited
                                    : AnimationKind::Instant;
  if (!f.animationsEnabled) {
    reason += (reason.empty() ? "" : "; ");
    reason += "system animation off: instant display";
  }
  c.degradeReason = reason.empty() ? "full capability tier" : reason;
  return c;
}

const char* BackdropText(BackdropKind k) {
  switch (k) {
    case BackdropKind::SystemAcrylic: return "system acrylic";
    case BackdropKind::LayeredSolidAlpha: return "layered alpha solid";
    case BackdropKind::OpaqueSystemColor: return "opaque system color";
  }
  return "unknown";
}

const char* ShapeText(ShapeKind k) {
  switch (k) {
    case ShapeKind::DwmRounded: return "dwm rounded";
    case ShapeKind::D2dSelfDrawn: return "d2d self-drawn";
    case ShapeKind::SystemDefault: return "system default";
  }
  return "unknown";
}

const char* DesktopProbeText(DesktopProbeKind k) {
  switch (k) {
    case DesktopProbeKind::Full: return "full";
    case DesktopProbeKind::ReadOnly: return "read-only";
    case DesktopProbeKind::Disabled: return "disabled";
  }
  return "unknown";
}

const char* AnimationText(AnimationKind k) {
  switch (k) {
    case AnimationKind::GpuComposited: return "gpu composited";
    case AnimationKind::Instant: return "instant";
  }
  return "unknown";
}

}  // namespace ld::core
