#pragma once

// Test-only synthetic protocol. Neither the generator nor the reporter accepts
// text from an editor. Keep the TSF v2 four-integer rows byte-stable.
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace epocanva::test::replay {

inline constexpr std::uint64_t kSeeds[] = {0x5eed000000000001ULL, 0x5eed000000000002ULL,
    0x5eed000000000003ULL, 0x5eed000000000004ULL, 0x5eed000000000005ULL};
inline constexpr std::size_t kMaximumOperations = 100000;
using Clock = std::chrono::steady_clock;
using Deadline = Clock::time_point;
inline constexpr auto kRunTimeout = std::chrono::seconds(120);

struct Budget {
  std::uint64_t milliseconds = 30000;
  std::uint64_t attempts = 256;
};
struct Options {
  std::string report, replay;
  std::uint64_t seed = 0;
  std::uint64_t operations = kMaximumOperations;
  bool self_test = false, force_fail = false;
  Budget reduction;
};
inline void Require(bool ok, const char* reason) {
  if (!ok) throw std::runtime_error(reason);
}

inline std::uint64_t Positive(std::string_view value, std::uint64_t maximum, bool hex = false) {
  if (hex) value.remove_prefix(2);
  std::uint64_t number = 0;
  const auto end = value.data() + value.size();
  const auto parsed = std::from_chars(value.data(), end, number, hex ? 16 : 10);
  Require(parsed.ec == std::errc{} && parsed.ptr == end && number > 0 && number <= maximum,
          "invalid numeric argument");
  return number;
}

inline Options Parse(int argc, char** argv) {
  Options options;
  std::vector<std::string_view> seen;
  bool explicit_count = false;
  for (int i = 1; i < argc; ++i) {
    const std::string_view flag = argv[i];
    Require(std::find(seen.begin(), seen.end(), flag) == seen.end(), "duplicate option");
    seen.push_back(flag);
    if (flag == "--force-fail") options.force_fail = true;
    else if (flag == "--self-test") options.self_test = true;
    else {
      Require(++i < argc, "missing option value");
      const std::string_view value = argv[i];
      Require(!value.empty() && value.substr(0, 2) != "--", "missing option value");
      if (flag == "--report") options.report = value;
      else if (flag == "--replay") options.replay = value;
      else if (flag == "--seed") {
        options.seed = Positive(value, std::numeric_limits<std::uint64_t>::max(), value.substr(0, 2) == "0x");
      } else if (flag == "--ops") {
        options.operations = Positive(value, kMaximumOperations);
        explicit_count = true;
      } else if (flag == "--reduce-ms") {
        options.reduction.milliseconds = Positive(value, Budget{}.milliseconds);
      } else if (flag == "--reduce-attempts") {
        options.reduction.attempts = Positive(value, Budget{}.attempts);
      } else throw std::runtime_error("unknown option");
    }
  }
  Require(!explicit_count || options.seed, "--ops requires --seed");
  Require((options.seed != 0) + !options.replay.empty() + options.force_fail + options.self_test <= 1,
          "conflicting modes");
  if (!options.replay.empty() && !options.report.empty()) {
    std::error_code ec;
    Require(!std::filesystem::equivalent(options.replay, options.report, ec) &&
            !std::filesystem::equivalent(options.replay, options.report + ".reduced.replay", ec),
            "replay and output overlap");
  }
  return options;
}

struct Operation { std::uint32_t kind, a, b, value; };
using Sequence = std::vector<Operation>;

inline Sequence Generate(std::uint64_t seed, std::size_t count, unsigned categories = 6) {
  Require(seed && count && count <= kMaximumOperations && categories, "invalid generator parameters");
  auto Next = [&]() {
    seed ^= seed >> 12; seed ^= seed << 25; seed ^= seed >> 27;
    return static_cast<std::uint32_t>((seed * 0x2545f4914f6cdd1dULL) >> 32);
  };
  Sequence operations;
  operations.reserve(count);
  for (std::size_t ordinal = 0; ordinal < count; ++ordinal) {
    const auto kind = ordinal < categories ? static_cast<unsigned>(ordinal) : Next() % categories;
    operations.push_back({kind, Next(), Next(), Next()});
  }
  return operations;
}

inline void WriteOperations(const std::string& path, const Sequence& operations,
                            std::string_view header = {}) {
  std::ofstream output(path, std::ios::binary | std::ios::trunc);
  if (!header.empty()) output << header << '\n';
  for (const auto& op : operations)
    output << op.kind << ' ' << op.a << ' ' << op.b << ' ' << op.value << '\n';
  output.close();
  Require(!output.fail(), "replay write failed");
}

inline Sequence ReadOperations(const std::string& path, unsigned max_kind = 6,
                               std::string_view header = {}) {
  std::ifstream input(path, std::ios::binary);
  Require(bool(input), "replay read failed");
  Sequence result;
  // At most four uint32 decimals, separators and a CR. Never allocate a row
  // based on file contents, and never echo rejected data in a diagnostic.
  char buffer[48];
  while (input.getline(buffer, sizeof(buffer))) {
    const auto bytes = static_cast<std::size_t>(input.gcount()) - (input.eof() ? 0 : 1);
    std::string_view row(buffer, bytes);
    if (!row.empty() && row.back() == '\r') row.remove_suffix(1);
    if (!header.empty()) {
      Require(row == header, "wrong replay format");
      header = {};
      continue;
    }
    Operation op{};
    for (auto* field : {&op.kind, &op.a, &op.b, &op.value}) {
      const auto parsed = std::from_chars(row.data(), row.data() + row.size(), *field);
      Require(parsed.ec == std::errc{}, "invalid replay operand");
      row.remove_prefix(static_cast<std::size_t>(parsed.ptr - row.data()));
      if (field != &op.value) {
        Require(!row.empty() && (row.front() == ' ' || row.front() == '\t'), "missing separator");
        while (!row.empty() && (row.front() == ' ' || row.front() == '\t')) row.remove_prefix(1);
      }
    }
    Require(row.empty() && op.kind <= max_kind && result.size() < kMaximumOperations,
            "invalid replay row or operation count");
    result.push_back(op);
  }
  Require(input.eof() && !input.bad() && !result.empty(), "empty or malformed replay");
  return result;
}

struct Reduction {
  Sequence best;
  unsigned attempts = 0;
  bool exhausted = false;
};

inline void WriteReduction(std::ostream& report, const Reduction& reduced) {
  report << ",\"attempts\":" << reduced.attempts << ",\"retained\":" << reduced.best.size()
         << ",\"exhausted\":" << (reduced.exhausted ? "true" : "false");
}

// The input is the observed failing prefix. Remove chunks, restarting on each
// success. Only a complete final singleton-deletion sweep proves 1-minimality.
// The runner observes the same absolute deadline, including during callbacks.
template <class Runner>
Reduction Minimize(Sequence sequence, const std::string& mismatch, Budget budget, Runner run) {
  Require(!mismatch.empty() && mismatch != "time-limit" && !sequence.empty() &&
          sequence.size() <= kMaximumOperations, "invalid reduction input");
  const auto deadline = Clock::now() + std::chrono::milliseconds(budget.milliseconds);
  Reduction result{std::move(sequence)};
  std::size_t partitions = 2;
  while (result.best.size() > 1) {
    const auto chunk = (result.best.size() + partitions - 1) / partitions;
    bool reduced = false;
    for (std::size_t first = 0; first < result.best.size(); first += chunk) {
      if (result.attempts >= budget.attempts || Clock::now() >= deadline) {
        result.exhausted = true;
        return result;
      }
      auto candidate = result.best;
      const auto last = std::min(first + chunk, candidate.size());
      candidate.erase(candidate.begin() + first, candidate.begin() + last);
      ++result.attempts;
      const auto measured = run(candidate, deadline);
      if (Clock::now() >= deadline || measured.mismatch == "time-limit") {
        result.exhausted = true;
        return result;
      }
      if (measured.mismatch == mismatch) {
        result.best = std::move(candidate);
        partitions = 2;
        reduced = true;
        break;
      }
    }
    if (!reduced) {
      if (chunk == 1) break;
      partitions = std::min(partitions * 2, result.best.size());
    }
  }
  return result;
}

}  // namespace epocanva::test::replay
