#pragma once

#include <string>

#include "ld/core/types.h"

namespace ld::core {

// Runtime capability probing replaces OS-version branching in business code.
// Business code only ever sees Capabilities.

enum class BackdropKind { SystemAcrylic, LayeredSolidAlpha, OpaqueSystemColor };
enum class ShapeKind { DwmRounded, D2dSelfDrawn, SystemDefault };
enum class DesktopProbeKind { Full, ReadOnly, Disabled };
enum class AnimationKind { GpuComposited, Instant };

constexpr unsigned kAcrylicMinBuild = 22621;  // Win11 22H2

struct ProbeFacts {
  unsigned osBuild = 0;
  bool transparencyEnabled = true;
  bool highContrast = false;
  bool animationsEnabled = true;
  bool desktopListViewFound = false;
  bool sameNativeArchitecture = true;
  bool journalWritable = true;
  bool managedPolicyRestricted = false;
};

struct Capabilities {
  BackdropKind backdrop = BackdropKind::OpaqueSystemColor;
  ShapeKind shape = ShapeKind::SystemDefault;
  bool useVariableFont = false;
  DesktopProbeKind desktopProbe = DesktopProbeKind::Disabled;
  AnimationKind animation = AnimationKind::Instant;
  bool safeMode = false;
  std::string degradeReason;
};

Capabilities ResolveCapabilities(const ProbeFacts& facts);

const char* BackdropText(BackdropKind k);
const char* ShapeText(ShapeKind k);
const char* DesktopProbeText(DesktopProbeKind k);
const char* AnimationText(AnimationKind k);

}  // namespace ld::core
