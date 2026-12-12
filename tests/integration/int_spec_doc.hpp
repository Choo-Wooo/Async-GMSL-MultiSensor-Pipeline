#pragma once

// Living Documentation annotations for the integration GTests.
//
// SV_SPEC records the executable specification of the running test as GTest
// properties. `--gtest_output=json:<file>` prints them on the test object and
// tools/gen_gtest_docs.py renders docs/TEST_SPECIFICATION.md from them.
//
//   spec_req    comma separated requirement ids (REQ-3.1 .. REQ-3.7)
//   spec_inv    comma separated design invariant ids (INV-1 .. INV-7) or ""
//   spec_title  short scenario title
//   spec_given  precondition
//   spec_when   action
//   spec_then   expected result
//   metric_<n>  optional measured value (SV_METRIC)
//
// The key names are shared with the unit test helpers in tests/common; this
// header is self-contained so the integration targets do not depend on them.
// Call SV_SPEC first in the test body so the specification is recorded even
// when a later assertion fails.

#include <gtest/gtest.h>

#include <sstream>
#include <string>
#include <type_traits>

namespace sv_it::spec {

inline void record(const char* req, const char* inv, const char* title, const char* given, const char* when,
                   const char* then) {
    ::testing::Test::RecordProperty("spec_req", req);
    ::testing::Test::RecordProperty("spec_inv", inv);
    ::testing::Test::RecordProperty("spec_title", title);
    ::testing::Test::RecordProperty("spec_given", given);
    ::testing::Test::RecordProperty("spec_when", when);
    ::testing::Test::RecordProperty("spec_then", then);
}

template <typename T>
inline void metric(const std::string& name, const T& value) {
    std::ostringstream text;
    if constexpr (std::is_same_v<T, bool>) {
        text << (value ? "true" : "false");
    } else if constexpr (std::is_integral_v<T> && sizeof(T) == 1) {
        text << static_cast<int>(value);  // print uint8_t/int8_t as numbers
    } else {
        text << value;
    }
    ::testing::Test::RecordProperty("metric_" + name, text.str());
}

}  // namespace sv_it::spec

#ifndef SV_SPEC
#define SV_SPEC(req, inv, title, given, when, then) ::sv_it::spec::record((req), (inv), (title), (given), (when), (then))
#endif

// Variadic so a value expression may contain template commas, e.g.
// SV_METRIC("ms", std::chrono::duration<double, std::milli>(d).count()).
#ifndef SV_METRIC
#define SV_METRIC(name, ...) ::sv_it::spec::metric((name), (__VA_ARGS__))
#endif
