#pragma once

#include <cstdint>

#include "ld/core/types.h"

namespace ld::core {

// Pure-logic drag/activate state machine. The hook adapter supplies samples;
// this layer decides what the gesture means without touching Win32, so the
// "drag A onto B" rule can be unit tested on any machine.

// -1 means "empty desktop space" (or a failed hit test).
struct DragSample {
  int item = -1;
  int x = 0;
  int y = 0;
  std::uint64_t tickMs = 0;
};

enum class DragVerdict { None, Merge, Activate };

struct DragOutcome {
  DragVerdict verdict = DragVerdict::None;
  int srcItem = -1;
  int dstItem = -1;
};

constexpr int kDragThresholdPx = 6;
constexpr std::uint64_t kMaxActivationMs = 900;

class DragDetector {
 public:
  void OnButtonDown(const DragSample& sample);
  void OnMouseMove(const DragSample& sample);
  DragOutcome OnButtonUp(const DragSample& sample);
  void Reset();

  bool IsDragging() const { return state_ == State::Dragging; }
  int SourceItem() const { return IsDragging() ? down_.item : -1; }

 private:
  enum class State { Idle, Pressed, Dragging };
  State state_ = State::Idle;
  DragSample down_{};
};

}  // namespace ld::core
