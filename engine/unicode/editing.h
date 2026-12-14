#pragma once

#include <cstdint>
#include <utility>

#include "unicode/boundary_map.h"

namespace epocanva::unicode {

// Supplied by the adapter under its host lock. Zero identities are invalid.
// Change generation on rebind and revision on every text, selection or ownership
// change, including cancellation. Supply only this session's owned composition.
struct HostView {
  std::u16string_view text_utf16;
  RangeUtf16 selection;
  std::optional<RangeUtf16> composition;
  std::uint64_t generation = 0;
  std::uint64_t revision = 0;
  bool editable = false;
};

enum class Action {
  Insert, ReplaceSelection, Select, MovePrevious, MoveNext, DeletePrevious, DeleteNext,
  BeginComposition, UpdateComposition, CommitComposition, CancelComposition
};

struct Command {
  Action action;
  std::u16string_view replacement_utf16{};
  RangeUtf16 selection{};  // only for Select
};

struct Splice {
  RangeUtf16 removed;
  std::u16string replacement_utf16;
};

// A selection-only proposal never asks the host for a text write.
struct Proposal {
  std::optional<Splice> splice;
  RangeUtf16 selection_after;
  std::optional<RangeUtf16> composition_after;
};

// One immutable, per-revision snapshot. No persistence, host calls or implicit
// acceptance. Consume the proposal under the same lock and recapture after edits.
class Snapshot {
 public:
  static std::optional<Snapshot> Capture(HostView host);
  std::optional<Proposal> Propose(HostView live, Command command) const;
  const BoundaryMap& boundaries() const { return map_; }

 private:
  Snapshot(HostView host, BoundaryMap map)
      : text_utf16_(host.text_utf16), selection_(host.selection), composition_(host.composition),
        generation_(host.generation), revision_(host.revision), map_(std::move(map)) {}
  std::u16string text_utf16_;
  RangeUtf16 selection_;
  std::optional<RangeUtf16> composition_;
  std::uint64_t generation_, revision_;
  BoundaryMap map_;
};

}  // namespace epocanva::unicode
