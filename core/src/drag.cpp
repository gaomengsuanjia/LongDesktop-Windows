#include "ld/core/drag.h"

namespace ld::core {
namespace {

bool MovedBeyondThreshold(const DragSample& a, const DragSample& b) {
  const long long dx = static_cast<long long>(a.x) - b.x;
  const long long dy = static_cast<long long>(a.y) - b.y;
  return dx * dx + dy * dy >=
         static_cast<long long>(kDragThresholdPx) * kDragThresholdPx;
}

}  // namespace

void DragDetector::Reset() {
  state_ = State::Idle;
  down_ = {};
}

void DragDetector::OnButtonDown(const DragSample& sample) {
  down_ = sample;
  state_ = State::Pressed;
}

void DragDetector::OnMouseMove(const DragSample& sample) {
  if (state_ == State::Pressed && MovedBeyondThreshold(sample, down_)) {
    state_ = State::Dragging;
  }
}

DragOutcome DragDetector::OnButtonUp(const DragSample& sample) {
  DragOutcome out;
  const State previous = state_;
  const DragSample down = down_;
  Reset();

  if (previous == State::Dragging) {
    // This is a gesture hint for diagnostics. Only an accepted OLE Drop
    // authorizes a real merge, never these mouse coordinates alone.
    if (down.item >= 0 && sample.item >= 0 && down.item != sample.item) {
      out.verdict = DragVerdict::Merge;
      out.srcItem = down.item;
      out.dstItem = sample.item;
    }
    return out;
  }

  if (previous == State::Pressed && sample.item >= 0 &&
      sample.item == down.item &&
      sample.tickMs >= down.tickMs &&
      sample.tickMs - down.tickMs <= kMaxActivationMs) {
    out.verdict = DragVerdict::Activate;
    out.srcItem = sample.item;
    out.dstItem = sample.item;
  }
  return out;
}

}  // namespace ld::core
