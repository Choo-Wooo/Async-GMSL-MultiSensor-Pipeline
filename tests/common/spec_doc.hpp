#pragma once

// Living documentation for GoogleTest suites.
//
// SV_SPEC attaches a Given/When/Then scenario and its requirement/invariant anchors to the
// running test through ::testing::Test::RecordProperty. Running a test binary with
// `--gtest_output=json:<file>` (or `xml:`) therefore emits an executable specification:
// every test case carries the keys below next to its pass/fail verdict.
//
// Shared property schema (identical for unit and integration suites):
//   spec_req      comma-separated requirement IDs REQ-3.1 .. REQ-3.7 (at least one)
//   spec_inv      comma-separated invariant IDs INV-1 .. INV-7, or "" when none applies
//   spec_title    scenario title
//   spec_given    precondition
//   spec_when     action under test
//   spec_then     expected outcome
//   metric_<name> optional measurement recorded with SV_METRIC(name, value)
//
// Encoding caveat (GoogleTest 1.11, Ubuntu 22.04): the JSON writer escapes every byte >= 0x80
// of a UTF-8 value as its own \u00XX code point, and the XML writer drops such bytes. Use the
// JSON report and repair each spec_* string with value.encode("latin-1").decode("utf-8")
// (Python), which restores the original UTF-8 text exactly. ASCII values need no repair.
//
// The invariant IDs are the seven design invariants of docs/INTEGRATED_DESIGN.md section 1.
// Malformed or duplicate IDs, empty scenario text and malformed metric names fail the test
// that declared them, so the generated document cannot silently drift from the schema.
//
// Usage (inside a TEST/TEST_F/TEST_P/TYPED_TEST body):
//   SV_SPEC("REQ-3.2", "INV-4", "2ms 경계값 통과 및 2ms+1ns 거부",
//           "3채널 동일 tick에 최대 오프셋 2,000,000ns / 2,000,001ns 주입",
//           "FrameSetAssembler::assemble 호출",
//           "2,000,000ns는 accepted, 2,000,001ns는 dropped(offset)");
//   SV_METRIC("max_offset_ns", 2000000);

#include <gtest/gtest.h>

#include <iomanip>
#include <locale>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>

namespace sv::test::spec {

inline constexpr std::string_view kRequirementPrefix = "REQ-3.";
inline constexpr std::string_view kInvariantPrefix = "INV-";
inline constexpr char kHighestId = '7';

[[nodiscard]] inline std::string_view trim(std::string_view text) noexcept {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
    return text;
}

// IDs are a fixed prefix followed by a single digit 1..7.
[[nodiscard]] inline bool valid_id(std::string_view id, std::string_view prefix) noexcept {
    if (id.size() != prefix.size() + 1 || id.substr(0, prefix.size()) != prefix) return false;
    const char digit = id.back();
    return digit >= '1' && digit <= kHighestId;
}

inline void check_ids(const char* file, int line, const char* key, std::string_view list,
                      std::string_view prefix, bool required) {
    if (trim(list).empty()) {
        if (required) ADD_FAILURE_AT(file, line) << "SV_SPEC " << key << " needs at least one ID";
        return;
    }
    std::set<std::string_view> seen;
    for (;;) {
        const auto comma = list.find(',');
        const std::string_view id = trim(list.substr(0, comma));
        if (!valid_id(id, prefix)) {
            ADD_FAILURE_AT(file, line) << "SV_SPEC " << key << ": invalid ID '" << id
                                       << "' (expected " << prefix << "1.." << prefix
                                       << kHighestId << ")";
        } else if (!seen.insert(id).second) {
            ADD_FAILURE_AT(file, line) << "SV_SPEC " << key << ": duplicate ID '" << id << "'";
        }
        if (comma == std::string_view::npos) break;
        list.remove_prefix(comma + 1);
    }
}

inline void record_text(const char* file, int line, const char* key, std::string_view value) {
    if (trim(value).empty()) ADD_FAILURE_AT(file, line) << "SV_SPEC " << key << " is empty";
    ::testing::Test::RecordProperty(key, std::string(value));
}

inline void record_spec(const char* file, int line, std::string_view req, std::string_view inv,
                        std::string_view title, std::string_view given, std::string_view when,
                        std::string_view then) {
    check_ids(file, line, "spec_req", req, kRequirementPrefix, true);
    check_ids(file, line, "spec_inv", inv, kInvariantPrefix, false);
    ::testing::Test::RecordProperty("spec_req", std::string(req));
    ::testing::Test::RecordProperty("spec_inv", std::string(inv));
    record_text(file, line, "spec_title", title);
    record_text(file, line, "spec_given", given);
    record_text(file, line, "spec_when", when);
    record_text(file, line, "spec_then", then);
}

[[nodiscard]] inline bool valid_metric_name(std::string_view name) noexcept {
    if (name.empty()) return false;
    for (const char c : name) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    }
    return true;
}

template<class T>
[[nodiscard]] std::string format_metric(const T& value) {
    using U = std::decay_t<T>;
    if constexpr (std::is_same_v<U, bool>) {
        return value ? "true" : "false";
    } else if constexpr (std::is_integral_v<U>) {
        return std::to_string(value);
    } else if constexpr (std::is_floating_point_v<U>) {
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out << std::setprecision(12) << value;
        return out.str();
    } else {
        return std::string(value);
    }
}

template<class T>
void record_metric(const char* file, int line, std::string_view name, const T& value) {
    if (!valid_metric_name(name)) {
        ADD_FAILURE_AT(file, line) << "SV_METRIC name '" << name << "' must match [a-z0-9_]+";
    }
    ::testing::Test::RecordProperty("metric_" + std::string(name), format_metric(value));
}

} // namespace sv::test::spec

// NOLINTBEGIN(cppcoreguidelines-macro-usage): __FILE__/__LINE__ capture needs macros.
#define SV_SPEC(req, inv, title, given, when, then)                                             \
    ::sv::test::spec::record_spec(__FILE__, __LINE__, (req), (inv), (title), (given), (when), \
                                  (then))
#define SV_METRIC(name, value) ::sv::test::spec::record_metric(__FILE__, __LINE__, (name), (value))
// NOLINTEND(cppcoreguidelines-macro-usage)
