#pragma once

#include <string>
#include <windows.h>

#include "ld/core/capabilities.h"
#include "ld/shell/desktop_probe.h"

namespace ld::ui {

// Collects the facts the pure-logic capability resolver needs. No OS-version
// branching is allowed outside this adapter.
unsigned OsBuild();
ld::core::ProbeFacts CollectProbeFacts(const ld::shell::DesktopProbe& probe,
                                       bool journalWritable);
ld::core::Capabilities ResolveCapabilities(
    const ld::shell::DesktopProbe& probe, bool journalWritable);

// Plain-text diagnostic for --status / the capability self-check page layout.
// Mirrors prototype/capability-check.html so issue reports need no back-and-forth.
std::string BuildDiagnosticText(const ld::core::ProbeFacts& facts,
                                const ld::core::Capabilities& caps,
                                const std::string& extraReason = {});

}  // namespace ld::ui
