#include "unicode/editing.h"

namespace epocanva::unicode {

std::optional<Snapshot> Snapshot::Capture(HostView host) {
  if (!host.editable || !host.generation || !host.revision) return std::nullopt;
  auto map = BoundaryMap::FromUtf16(host.text_utf16);
  if (!map || !map->IsSelection(host.selection)) return std::nullopt;
  if (host.composition &&
      (!map->IsSelection(*host.composition) || host.composition->collapsed() ||
       host.selection.start_utf16 < host.composition->start_utf16 ||
       host.selection.end_utf16 > host.composition->end_utf16)) return std::nullopt;
  return Snapshot(host, std::move(*map));
}

std::optional<Proposal> Snapshot::Propose(HostView live, Command command) const {
  if (!live.editable || live.generation != generation_ || live.revision != revision_ ||
      !(live.selection == selection_) || !(live.composition == composition_) ||
      live.text_utf16 != text_utf16_) return std::nullopt;

  const auto action = command.action;
  const auto replacement = command.replacement_utf16;
  const bool needs_composition = action == Action::UpdateComposition ||
      action == Action::CommitComposition || action == Action::CancelComposition;
  if (needs_composition != composition_.has_value()) return std::nullopt;
  if (action != Action::Select && !(command.selection == RangeUtf16{})) return std::nullopt;

  RangeUtf16 removed = selection_;
  switch (action) {
    case Action::Select:
      if (!replacement.empty() || !map_.IsSelection(command.selection)) return std::nullopt;
      return Proposal{std::nullopt, command.selection, std::nullopt};
    case Action::MovePrevious:
    case Action::MoveNext:
    case Action::DeletePrevious:
    case Action::DeleteNext: {
      // Never silently collapse a range or delete more than one cluster.
      if (!replacement.empty() || !selection_.collapsed()) return std::nullopt;
      const bool backward = action == Action::MovePrevious || action == Action::DeletePrevious;
      const auto adjacent = backward ? map_.Previous(selection_.start_utf16)
                                     : map_.Next(selection_.end_utf16);
      if (!adjacent) return std::nullopt;
      if (action == Action::MovePrevious || action == Action::MoveNext)
        return Proposal{std::nullopt, {*adjacent, *adjacent}, std::nullopt};
      if (backward) removed.start_utf16 = *adjacent;
      else removed.end_utf16 = *adjacent;
      break;
    }
    case Action::Insert:
    case Action::BeginComposition:
      if (!selection_.collapsed() || replacement.empty()) return std::nullopt;
      break;
    case Action::ReplaceSelection:
      if (selection_.collapsed()) return std::nullopt;
      break;
    case Action::UpdateComposition:
    case Action::CommitComposition:
    case Action::CancelComposition:
      if (replacement.empty() != (action == Action::CancelComposition)) return std::nullopt;
      removed = *composition_;
      break;
    default:
      return std::nullopt;
  }

  const auto removed_utf16 = removed.end_utf16 - removed.start_utf16;
  if (replacement.size() > text_utf16_.max_size() - (text_utf16_.size() - removed_utf16))
    return std::nullopt;
  auto after = text_utf16_;
  after.replace(removed.start_utf16, removed_utf16, replacement);
  // A splice can merge previously separate clusters (e.g. two RIs). Check the
  // resulting caret and both owned edges in context, without snapping either.
  const auto boundaries_after = BoundaryMap::FromUtf16(after);
  const auto caret_utf16 = removed.start_utf16 + replacement.size();
  if (!boundaries_after || !boundaries_after->IsGraphemeBoundary(caret_utf16)) return std::nullopt;
  std::optional<RangeUtf16> owned;
  if (action == Action::BeginComposition || action == Action::UpdateComposition) {
    if (!boundaries_after->IsGraphemeBoundary(removed.start_utf16)) return std::nullopt;
    owned = RangeUtf16{removed.start_utf16, caret_utf16};
  }
  return Proposal{Splice{removed, std::u16string(replacement)}, {caret_utf16, caret_utf16}, owned};
}

}  // namespace epocanva::unicode
