// sv_net integration tests: status JSON schema from docs/CONTRACTS.md, command
// parsing, HTTP failure isolation and a status body produced by a real Session.

#include "int_helpers.hpp"
#include "int_spec_doc.hpp"

#include "sv/net_adapters.hpp"
#include "sv/sensor_sources.hpp"
#include "sv/session.hpp"
#include "sv/status.hpp"
#include "sv/status_reporter.hpp"
#include "sv/synthetic_source.hpp"
#include "sv/time.hpp"

#include <gtest/gtest.h>
#include <mosquitto.h>
#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cmath>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace {

namespace fs = std::filesystem;
using Json = nlohmann::json;
using namespace std::chrono_literals;

const std::set<std::string> kStates{"idle", "starting", "running", "stopping", "failed"};
const std::set<std::string> kBases{"simulation", "host_observation", "source_clock", "hardware"};

sv::StatusSnapshot make_full_snapshot() {
    sv::StatusSnapshot status;
    status.collector_id = "sv-it";
    status.boot_seq = 7;
    status.run_id = "20261212T000000Z";
    status.status_seq = 42;
    status.state = sv::CollectorState::Running;
    status.generated_at = "2026-12-12T00:00:01Z";
    for (std::size_t ch = 0; ch < 2; ++ch) {
        sv::ChannelStatus channel;
        channel.id = ch;
        channel.fps = 25.0;
        channel.queue_length = ch + 1;
        channel.encoded_fps = 24.5;
        channel.written_fps = 24.0;
        channel.sync_basis = ch == 0 ? sv::SyncBasis::Simulation : sv::SyncBasis::HostObservation;
        channel.source_epoch = ch * 3;
        status.channel_status.push_back(channel);
    }
    auto& sync = status.sync_status;
    sync.max_offset_ms = 1.75;
    sync.p99_offset_ms = 1.5;
    sync.locked = true;
    sync.exposure_verified = false;
    sync.sync_basis = sv::SyncBasis::Simulation;
    sync.dropped = sv::DroppedCounts{1, 2, 3, 4};
    sync.sync_passed = 100;
    sync.accepted_sets = 96;
    sync.written_sets = 90;
    sync.expected_sets = 2 + 3 + 1 + 100;
    sync.dropped_sets = 10;
    sync.sync_success_rate = 0.9;
    sync.min_prefetch_margin_ms = 12.5;
    sync.max_lateness_ms = 0.8;
    sync.max_source_age_ms = 3.25;
    sync.last_valid_time = "2026-12-12T00:00:00.960Z";
    status.sensor_status.temperature = 21.5;
    status.sensor_status.humidity = 40.0;
    status.sensor_status.acceleration = 9.81;
    status.sensor_status.age_ms = 50.0;
    status.saved_files.push_back(
        sv::SavedFileInfo{"run_a/segment_000/channel_0.h264", "a", 0, 1000, std::optional<std::size_t>(std::size_t{0})});
    status.saved_files.push_back(sv::SavedFileInfo{"run_a/segment_000/sets.csv", "a", 0, 200, std::nullopt});
    status.total_files = 75;
    status.incomplete_segments = 1;
    status.last_command_id = "cmd-1";
    status.last_command_result = "accepted";
    status.last_error = std::nullopt;
    status.http_failures = 3;
    return status;
}

bool is_uint(const Json& value) { return value.is_number_unsigned() || (value.is_number_integer() && value.get<std::int64_t>() >= 0); }

void expect_nullable_number(const Json& object, const char* key) {
    ASSERT_TRUE(object.contains(key)) << key << " must be present (null when unavailable)";
    EXPECT_TRUE(object.at(key).is_null() || object.at(key).is_number()) << key;
}

void expect_nullable_string(const Json& object, const char* key) {
    ASSERT_TRUE(object.contains(key)) << key << " must be present (null when unavailable)";
    EXPECT_TRUE(object.at(key).is_null() || object.at(key).is_string()) << key;
}

void expect_all_numbers_finite(const Json& value, const std::string& where) {
    if (value.is_number_float()) {
        EXPECT_TRUE(std::isfinite(value.get<double>())) << where;
    } else if (value.is_object()) {
        for (auto it = value.begin(); it != value.end(); ++it) expect_all_numbers_finite(it.value(), where + "." + it.key());
    } else if (value.is_array()) {
        for (std::size_t i = 0; i < value.size(); ++i) expect_all_numbers_finite(value.at(i), where + "[" + std::to_string(i) + "]");
    }
}

// Presence and type of every field of the status body in docs/CONTRACTS.md.
void expect_status_schema(const Json& j) {
    ASSERT_TRUE(j.is_object());
    for (const char* key : {"schema_version", "collector_id", "boot_seq", "run_id", "status_seq", "state",
                            "generated_at", "channel_status", "sync_status", "sensor_status", "saved_files",
                            "total_files", "incomplete_segments", "last_command_id", "last_command_result",
                            "last_error", "http_failures"}) {
        ASSERT_TRUE(j.contains(key)) << "missing root key " << key;
    }
    EXPECT_TRUE(j.at("schema_version").is_number_integer());
    EXPECT_EQ(j.at("schema_version"), 1);
    EXPECT_TRUE(j.at("collector_id").is_string());
    EXPECT_TRUE(is_uint(j.at("boot_seq")));
    EXPECT_TRUE(j.at("run_id").is_string());
    EXPECT_TRUE(is_uint(j.at("status_seq")));
    ASSERT_TRUE(j.at("state").is_string());
    EXPECT_EQ(kStates.count(j.at("state").get<std::string>()), 1U) << j.at("state");
    ASSERT_TRUE(j.at("generated_at").is_string());
    EXPECT_TRUE(is_uint(j.at("total_files")));
    EXPECT_TRUE(is_uint(j.at("incomplete_segments")));
    EXPECT_TRUE(is_uint(j.at("http_failures")));
    expect_nullable_string(j, "last_command_id");
    expect_nullable_string(j, "last_command_result");
    expect_nullable_string(j, "last_error");

    ASSERT_TRUE(j.at("channel_status").is_array());
    for (const auto& channel : j.at("channel_status")) {
        ASSERT_TRUE(channel.is_object());
        for (const char* key : {"id", "queue_length", "source_epoch"}) {
            ASSERT_TRUE(channel.contains(key)) << "channel_status." << key;
            EXPECT_TRUE(is_uint(channel.at(key))) << "channel_status." << key;
        }
        for (const char* key : {"fps", "encoded_fps", "written_fps"}) {
            ASSERT_TRUE(channel.contains(key)) << "channel_status." << key;
            EXPECT_TRUE(channel.at(key).is_number()) << "channel_status." << key;
        }
        ASSERT_TRUE(channel.contains("sync_basis"));
        ASSERT_TRUE(channel.at("sync_basis").is_string());
        EXPECT_EQ(kBases.count(channel.at("sync_basis").get<std::string>()), 1U);
    }

    const Json& sync = j.at("sync_status");
    ASSERT_TRUE(sync.is_object());
    for (const char* key : {"max_offset_ms", "p99_offset_ms", "sync_success_rate", "max_lateness_ms"}) {
        ASSERT_TRUE(sync.contains(key)) << "sync_status." << key;
        EXPECT_TRUE(sync.at(key).is_number()) << "sync_status." << key;
    }
    for (const char* key : {"locked", "exposure_verified"}) {
        ASSERT_TRUE(sync.contains(key)) << "sync_status." << key;
        EXPECT_TRUE(sync.at(key).is_boolean()) << "sync_status." << key;
    }
    ASSERT_TRUE(sync.contains("sync_basis"));
    ASSERT_TRUE(sync.at("sync_basis").is_string());
    EXPECT_EQ(kBases.count(sync.at("sync_basis").get<std::string>()), 1U);
    for (const char* key : {"expected_sets", "sync_passed", "accepted_sets", "written_sets", "dropped_sets"}) {
        ASSERT_TRUE(sync.contains(key)) << "sync_status." << key;
        EXPECT_TRUE(is_uint(sync.at(key))) << "sync_status." << key;
    }
    ASSERT_TRUE(sync.contains("dropped"));
    ASSERT_TRUE(sync.at("dropped").is_object());
    for (const char* key : {"offset", "missing", "timeout", "overload"}) {
        ASSERT_TRUE(sync.at("dropped").contains(key)) << "sync_status.dropped." << key;
        EXPECT_TRUE(is_uint(sync.at("dropped").at(key))) << "sync_status.dropped." << key;
    }
    const double rate = sync.at("sync_success_rate").get<double>();
    EXPECT_GE(rate, 0.0);
    EXPECT_LE(rate, 1.0);
    expect_nullable_number(sync, "min_prefetch_margin_ms");
    expect_nullable_number(sync, "max_source_age_ms");
    expect_nullable_string(sync, "last_valid_time");

    const Json& sensor = j.at("sensor_status");
    ASSERT_TRUE(sensor.is_object());
    for (const char* key : {"temperature", "humidity", "acceleration", "age_ms"}) expect_nullable_number(sensor, key);

    ASSERT_TRUE(j.at("saved_files").is_array());
    for (const auto& file : j.at("saved_files")) {
        ASSERT_TRUE(file.is_object());
        ASSERT_TRUE(file.contains("path") && file.at("path").is_string());
        EXPECT_EQ(file.at("path").get<std::string>().find(".part"), std::string::npos) << file.at("path");
        ASSERT_TRUE(file.contains("run_id") && file.at("run_id").is_string());
        ASSERT_TRUE(file.contains("segment_id"));
        EXPECT_TRUE(is_uint(file.at("segment_id")));
        ASSERT_TRUE(file.contains("bytes"));
        EXPECT_TRUE(is_uint(file.at("bytes")));
        ASSERT_TRUE(file.contains("channel")) << "channel is nullable but must be present";
        EXPECT_TRUE(file.at("channel").is_null() || is_uint(file.at("channel")));
    }
    expect_all_numbers_finite(j, "$");
}

Json serialize(const sv::StatusSnapshot& status) {
    std::string text;
    EXPECT_NO_THROW(text = sv::status_json(status));
    Json parsed;
    EXPECT_NO_THROW(parsed = Json::parse(text)) << text;
    return parsed;
}

// ============================================================ status_json

TEST(StatusJson, FullSnapshotMatchesContractSchemaAndValues) {
    SV_SPEC("REQ-3.4,REQ-3.6", "INV-3,INV-4", "상태 JSON이 서버 계약 스키마·값과 일치",
            "모든 필드가 채워진 StatusSnapshot",
            "sv::status_json으로 직렬화해 파싱",
            "CONTRACTS.md 상태 본문의 모든 필드·타입이 존재하고 max/p99 오프셋, dropped 4종, 회계 값이 그대로 공개");
    const sv::StatusSnapshot status = make_full_snapshot();
    const Json j = serialize(status);
    ASSERT_NO_FATAL_FAILURE(expect_status_schema(j));
    EXPECT_EQ(j.at("collector_id"), "sv-it");
    EXPECT_EQ(j.at("boot_seq"), 7);
    EXPECT_EQ(j.at("run_id"), "20261212T000000Z");
    EXPECT_EQ(j.at("status_seq"), 42);
    EXPECT_EQ(j.at("state"), "running");
    EXPECT_EQ(j.at("generated_at"), "2026-12-12T00:00:01Z");
    ASSERT_EQ(j.at("channel_status").size(), 2U);
    EXPECT_EQ(j.at("channel_status").at(0).at("sync_basis"), "simulation");
    EXPECT_EQ(j.at("channel_status").at(1).at("sync_basis"), "host_observation");
    EXPECT_EQ(j.at("channel_status").at(1).at("queue_length"), 2);
    EXPECT_EQ(j.at("channel_status").at(1).at("source_epoch"), 3);
    EXPECT_DOUBLE_EQ(j.at("channel_status").at(0).at("encoded_fps").get<double>(), 24.5);
    const Json& sync = j.at("sync_status");
    EXPECT_DOUBLE_EQ(sync.at("max_offset_ms").get<double>(), 1.75);
    EXPECT_EQ(sync.at("locked"), true);
    EXPECT_EQ(sync.at("exposure_verified"), false);
    EXPECT_EQ(sync.at("dropped").at("offset"), 1);
    EXPECT_EQ(sync.at("dropped").at("missing"), 2);
    EXPECT_EQ(sync.at("dropped").at("timeout"), 3);
    EXPECT_EQ(sync.at("dropped").at("overload"), 4);
    EXPECT_EQ(sync.at("expected_sets"), 106);
    EXPECT_EQ(sync.at("written_sets"), 90);
    EXPECT_DOUBLE_EQ(sync.at("min_prefetch_margin_ms").get<double>(), 12.5);
    EXPECT_DOUBLE_EQ(sync.at("max_source_age_ms").get<double>(), 3.25);
    EXPECT_EQ(sync.at("last_valid_time"), "2026-12-12T00:00:00.960Z");
    EXPECT_DOUBLE_EQ(j.at("sensor_status").at("temperature").get<double>(), 21.5);
    ASSERT_EQ(j.at("saved_files").size(), 2U);
    EXPECT_EQ(j.at("saved_files").at(0).at("channel"), 0);
    EXPECT_TRUE(j.at("saved_files").at(1).at("channel").is_null());
    EXPECT_EQ(j.at("saved_files").at(0).at("bytes"), 1000);
    EXPECT_EQ(j.at("total_files"), 75);
    EXPECT_EQ(j.at("incomplete_segments"), 1);
    EXPECT_EQ(j.at("last_command_id"), "cmd-1");
    EXPECT_EQ(j.at("last_command_result"), "accepted");
    EXPECT_TRUE(j.at("last_error").is_null());
    EXPECT_EQ(j.at("http_failures"), 3);
}

TEST(StatusJson, DefaultSnapshotPrintsNullsForUnavailableValues) {
    SV_SPEC("REQ-3.4,REQ-3.6", "", "측정값이 없으면 nullable 필드를 null로 출력",
            "기본값 StatusSnapshot(첫 start 이전)",
            "상태 JSON으로 직렬화",
            "state=idle, run_id=\"\", http_failures=0이고 명령·오류·센서·prefetch 필드는 생략이 아니라 null");
    sv::StatusSnapshot status;
    status.generated_at = "2026-12-12T00:00:00Z";
    const Json j = serialize(status);
    ASSERT_NO_FATAL_FAILURE(expect_status_schema(j));
    EXPECT_EQ(j.at("state"), "idle");
    EXPECT_EQ(j.at("run_id"), "") << "run_id is empty before the first start";
    EXPECT_EQ(j.at("http_failures"), 0);
    EXPECT_TRUE(j.at("channel_status").empty());
    EXPECT_TRUE(j.at("saved_files").empty());
    for (const char* key : {"last_command_id", "last_command_result", "last_error"}) {
        EXPECT_TRUE(j.at(key).is_null()) << key;
    }
    const Json& sync = j.at("sync_status");
    for (const char* key : {"min_prefetch_margin_ms", "max_source_age_ms", "last_valid_time"}) {
        EXPECT_TRUE(sync.at(key).is_null()) << key;
    }
    for (const char* key : {"temperature", "humidity", "acceleration", "age_ms"}) {
        EXPECT_TRUE(j.at("sensor_status").at(key).is_null()) << key;
    }
}

TEST(StatusJson, StatesAndSyncBasesAreLowercaseContractStrings) {
    SV_SPEC("REQ-3.4,REQ-3.5,REQ-3.6", "INV-4", "state와 sync_basis는 소문자 계약 문자열",
            "5개 수집기 상태와 4개 동기화 근거 값",
            "각 값으로 상태 JSON을 직렬화",
            "idle/starting/running/stopping/failed 및 simulation/host_observation/source_clock/hardware로 정확히 출력");
    const std::vector<std::pair<sv::CollectorState, std::string>> states{
        {sv::CollectorState::Idle, "idle"},         {sv::CollectorState::Starting, "starting"},
        {sv::CollectorState::Running, "running"},   {sv::CollectorState::Stopping, "stopping"},
        {sv::CollectorState::Failed, "failed"},
    };
    for (const auto& [state, name] : states) {
        sv::StatusSnapshot status = make_full_snapshot();
        status.state = state;
        EXPECT_EQ(serialize(status).at("state"), name);
    }
    const std::vector<std::pair<sv::SyncBasis, std::string>> bases{
        {sv::SyncBasis::Simulation, "simulation"},
        {sv::SyncBasis::HostObservation, "host_observation"},
        {sv::SyncBasis::SourceClock, "source_clock"},
        {sv::SyncBasis::Hardware, "hardware"},
    };
    for (const auto& [basis, name] : bases) {
        sv::StatusSnapshot status = make_full_snapshot();
        status.sync_status.sync_basis = basis;
        status.channel_status.at(0).sync_basis = basis;
        const Json j = serialize(status);
        EXPECT_EQ(j.at("sync_status").at("sync_basis"), name);
        EXPECT_EQ(j.at("channel_status").at(0).at("sync_basis"), name);
    }
}

TEST(StatusJson, EscapesStringsIntoValidJson) {
    SV_SPEC("REQ-3.4,REQ-3.6", "", "문자열 필드를 올바른 JSON으로 이스케이프",
            "따옴표·역슬래시·개행·제어 문자가 든 collector_id와 last_error",
            "상태 JSON으로 직렬화해 파싱",
            "파싱이 성공하고 원래 문자열이 그대로 복원");
    sv::StatusSnapshot status = make_full_snapshot();
    status.collector_id = "sv-\"01\"\\x";
    status.last_error = "disk\nfull\t\x01";
    const Json j = serialize(status);
    EXPECT_EQ(j.at("collector_id"), "sv-\"01\"\\x");
    EXPECT_EQ(j.at("last_error"), "disk\nfull\t\x01");
}

// ============================================================ parse_command

TEST(ParseCommand, AcceptsStartAndStopWithOptionalTargetBootSeq) {
    SV_SPEC("REQ-3.5,REQ-3.6", "", "video/control start·stop 명령과 선택적 target_boot_seq 해석",
            "start(target_boot_seq=7), stop, 공백이 섞인 start 페이로드",
            "sv::parse_command 호출",
            "action·command_id·target_boot_seq가 정확히 해석되고 target_boot_seq가 없으면 비어 있음");
    std::optional<sv::Command> start;
    ASSERT_NO_THROW(start = sv::parse_command(R"({"command":"start","command_id":"abc","target_boot_seq":7})"));
    ASSERT_TRUE(start.has_value());
    EXPECT_EQ(start->action, sv::Action::Start);
    EXPECT_EQ(start->command_id, "abc");
    ASSERT_TRUE(start->target_boot_seq.has_value());
    EXPECT_EQ(*start->target_boot_seq, 7U);

    std::optional<sv::Command> stop;
    ASSERT_NO_THROW(stop = sv::parse_command(R"({"command":"stop","command_id":"x-1"})"));
    ASSERT_TRUE(stop.has_value());
    EXPECT_EQ(stop->action, sv::Action::Stop);
    EXPECT_EQ(stop->command_id, "x-1");
    EXPECT_FALSE(stop->target_boot_seq.has_value());

    std::optional<sv::Command> spaced;
    ASSERT_NO_THROW(spaced = sv::parse_command(" { \"command_id\" : \"z\" , \"command\" : \"start\" } "));
    ASSERT_TRUE(spaced.has_value());
    EXPECT_EQ(spaced->action, sv::Action::Start);
}

TEST(ParseCommand, CollectorTargetIsOptionalAndStrict) {
    SV_SPEC("REQ-3.5", "", "Collector target", "JSON command", "Parse", "Reject malformed targets");
    Json body = {{"command", "stop"}, {"command_id", "A"}, {"target_collector_id", "east"}};
    auto cmd = sv::parse_command(body.dump());
    ASSERT_TRUE(cmd);
    EXPECT_EQ(cmd->target_collector_id, "east");
    body["target_boot_seq"] = 7;
    cmd = sv::parse_command(body.dump());
    ASSERT_TRUE(cmd);
    EXPECT_EQ(cmd->target_boot_seq, 7U);
    EXPECT_EQ(cmd->target_collector_id, "east");
    for (const auto& target : Json::array({"", 1, false, nullptr, Json::array()})) {
        body["target_collector_id"] = target;
        EXPECT_FALSE(sv::parse_command(body.dump()));
    }
}

TEST(ParseCommand, RejectsMalformedPayloadsWithoutThrowing) {
    SV_SPEC("REQ-3.5,REQ-3.6", "", "잘못된 제어 페이로드는 예외 없이 거부",
            "빈 문자열·비JSON·알 수 없는 명령·대문자·빈 ID·음수/문자열/실수 boot_seq 등 14개 페이로드",
            "sv::parse_command 호출",
            "모두 예외 없이 nullopt를 반환");
    const std::vector<std::string> invalid{
        "",
        "not json",
        "{",
        "[]",
        "null",
        R"({})",
        R"({"command":"pause","command_id":"a"})",
        R"({"command":"START","command_id":"a"})",
        R"({"command":5,"command_id":"a"})",
        R"({"command":"start","command_id":""})",
        R"({"command":"start","command_id":7})",
        R"({"command":"start","command_id":"a","target_boot_seq":-1})",
        R"({"command":"start","command_id":"a","target_boot_seq":"7"})",
        R"({"command":"start","command_id":"a","target_boot_seq":1.5})",
    };
    for (const auto& payload : invalid) {
        std::optional<sv::Command> parsed;
        EXPECT_NO_THROW(parsed = sv::parse_command(payload)) << payload;
        EXPECT_FALSE(parsed.has_value()) << "accepted invalid payload: " << payload;
    }
}

// ============================================================ HTTP failure path

sv::NetworkConfig refused_endpoint() {
    sv::NetworkConfig network;
    network.enabled = true;
    network.http_url = "http://127.0.0.1:1/status";  // nothing listens on port 1
    network.mqtt_host = "127.0.0.1";
    network.mqtt_port = 1;
    return network;
}

TEST(NetworkIntegration, RemoteControlCanBeDisabledWithoutLosingStatus) {
    SV_SPEC("REQ-3.5", "", "MQTT control", "Isolated broker", "Send both topics", "Status remains available");
    // Read the test environment before starting any MQTT threads.
    const auto* port = std::getenv("SV_TEST_MQTT_PORT"); // NOLINT(concurrency-mt-unsafe)
    if (!port) GTEST_SKIP() << "Set SV_TEST_MQTT_PORT to an isolated local broker port";
    sv::NetworkRuntime runtime;
    sv::NetworkConfig config;
    config.mqtt_port = std::stoi(port);
    struct Observations {
        bool subscribed{};
        bool online{};
        bool offline{};
        bool status{};
    } observed;
    std::unique_ptr<mosquitto, decltype(&mosquitto_destroy)> probe(
        mosquitto_new(nullptr, true, &observed), mosquitto_destroy);
    ASSERT_TRUE(probe);
    mosquitto_message_callback_set(probe.get(), [](mosquitto*, void* data, const mosquitto_message* msg) {
        if (msg->retain || !msg->payload) return;
        auto& seen = *static_cast<Observations*>(data);
        const std::string body(static_cast<const char*>(msg->payload), static_cast<std::size_t>(msg->payloadlen));
        if (std::string(msg->topic) == "video/availability") {
            if (body == "online") seen.online = true;
            if (body == "offline") seen.offline = true;
        } else if (std::string(msg->topic) == "video/status") {
            const auto report = Json::parse(body, nullptr, false);
            seen.status = report.contains("collector_id") && report.at("collector_id") == "sv-it";
        }
    });
    mosquitto_subscribe_callback_set(probe.get(), [](mosquitto*, void* data, int, int, const int*) {
        static_cast<Observations*>(data)->subscribed = true;
    });
    ASSERT_EQ(mosquitto_connect(probe.get(), "127.0.0.1", config.mqtt_port, 20), MOSQ_ERR_SUCCESS);
    ASSERT_EQ(mosquitto_subscribe(probe.get(), nullptr, "video/+", 1), MOSQ_ERR_SUCCESS);
    const auto pump_until = [&probe](auto ready) {
        const auto deadline = std::chrono::steady_clock::now() + 3s;
        while (!ready()) {
            if (std::chrono::steady_clock::now() >= deadline ||
                mosquitto_loop(probe.get(), 20, 1) != MOSQ_ERR_SUCCESS) return false;
        }
        return true;
    };
    ASSERT_TRUE(pump_until([&] { return observed.subscribed; }));
    for (bool enabled : {false, true}) {
        SCOPED_TRACE(enabled);
        observed = {};
        config.remote_control_enabled = enabled;
        std::atomic<bool> global{}, scoped{};
        auto client = sv::make_mqtt_client(config, "sv-it");
        client->start([&](const sv::Command& cmd) {
            if (cmd.command_id == "global") global = true;
            if (cmd.command_id == "scoped" && cmd.target_collector_id == "sv-it") scoped = true;
        });
        ASSERT_TRUE(pump_until([&] { return observed.online; }));
        const auto send = [&probe](const char* topic, const std::string& body) {
            return mosquitto_publish(probe.get(), nullptr, topic, static_cast<int>(body.size()),
                                     body.data(), 1, false);
        };
        ASSERT_EQ(send("video/control", R"({"command":"start","command_id":"global"})"), MOSQ_ERR_SUCCESS);
        ASSERT_EQ(send("video/sv-it/control",
                       R"({"command":"stop","command_id":"scoped","target_collector_id":"sv-it"})"),
                  MOSQ_ERR_SUCCESS);
        ASSERT_TRUE(client->publish(make_full_snapshot()));
        ASSERT_TRUE(pump_until([&] { return observed.status && (!enabled || (global && scoped)); }));
        client->stop();
        ASSERT_TRUE(pump_until([&] { return observed.offline; }));
        EXPECT_EQ(global.load(), enabled);
        EXPECT_EQ(scoped.load(), enabled);
    }
}

TEST(NetworkIntegration, HttpPostToRefusedPortFailsWithoutThrowing) {
    SV_SPEC("REQ-3.4", "INV-6", "연결 거부된 HTTP POST는 제한 시간 안에 실패를 반환",
            "아무도 듣지 않는 127.0.0.1:1/status로 설정한 libcurl 클라이언트",
            "상태 스냅샷을 두 번 POST",
            "두 번 모두 예외 없이 false를 반환하고 연결 2 s/전체 4 s 제한으로 5 s 안에 끝나며 클라이언트는 재사용 가능");
    sv::NetworkRuntime runtime;
    std::unique_ptr<sv::IHttpClient> client;
    ASSERT_NO_THROW(client = sv::make_http_client(refused_endpoint()));
    ASSERT_TRUE(client);
    bool ok = true;
    const auto start = std::chrono::steady_clock::now();
    EXPECT_NO_THROW(ok = client->post(make_full_snapshot()));
    EXPECT_FALSE(ok);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    SV_METRIC("refused_post_ms", std::chrono::duration<double, std::milli>(elapsed).count());
    EXPECT_LT(elapsed, 5s) << "connect/total timeouts are 2/4 s";
    EXPECT_NO_THROW(ok = client->post(make_full_snapshot())) << "client stays usable after a failure";
    EXPECT_FALSE(ok);
}

TEST(NetworkIntegration, StatusReporterCountsHttpFailuresWithoutPropagating) {
    SV_SPEC("REQ-3.4", "INV-6", "StatusReporter는 HTTP 실패를 세기만 하고 전파하지 않음",
            "연결 거부 엔드포인트를 쓰는 실제 HTTP 클라이언트와 25 s 주기 StatusReporter",
            "reporter를 시작해 부팅 보고(H0)를 보낸 뒤 stop()",
            "http_failures가 1 이상 증가하고 예외 없이 정지");
    sv::NetworkRuntime runtime;
    std::unique_ptr<sv::IHttpClient> client = sv::make_http_client(refused_endpoint());
    ASSERT_TRUE(client);
    sv::SystemClock clock;
    sv::StatusBoard board;
    {
        sv::StatusReporter reporter(board, *client, clock, std::chrono::seconds(25));
        ASSERT_NO_THROW(reporter.start());
        const auto deadline = std::chrono::steady_clock::now() + 10s;
        while (board.snapshot().http_failures == 0 && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(20ms);
        }
        reporter.stop();
    }
    SV_METRIC("http_failures", board.snapshot().http_failures);
    EXPECT_GE(board.snapshot().http_failures, 1U) << "the boot report (H0) failure must be counted";
}

// ============================================================ session -> status body

TEST(NetworkIntegration, StatusBodyFromRealSessionReportsOnlyCommittedFiles) {
    SV_SPEC("REQ-3.4,REQ-3.6,REQ-3.7", "INV-3,INV-5", "실제 세션의 상태 본문은 커밋된 파일만 보고",
            "합성 3채널 30 tick 세션 실행 후의 StatusBoard",
            "next_report()로 발신 스냅샷을 만들어 status_json으로 직렬화",
            "스키마가 유효하고 .part 경로가 없으며 saved_files가 커밋된 구간의 실제 파일·크기와 일치, status_seq는 단조 증가");
    sv_it::TempDir tmp("net_session");
    sv::Config config;
    config.collector_id = "sv-it";
    config.video.width = 320;
    config.video.height = 240;
    config.sources.assign(3, sv::SyntheticSourceConfig{});
    config.out = tmp.path() / "out";
    config.segment_ns = 1'000'000'000;
    config.min_free_bytes = 1024ULL * 1024ULL;
    config.max_sets = 30;
    config.network.enabled = false;
    ASSERT_NO_THROW(sv::validate_config(config));

    auto recorder = std::make_shared<sv_it::EncodeRecorder>();
    sv::SessionResources resources;
    for (std::size_t ch = 0; ch < 3; ++ch) {
        sv::SyntheticSourceConfig source;
        source.seed = static_cast<std::uint32_t>(ch + 1);
        resources.sources.push_back(std::make_unique<sv::SyntheticVideoSource>(config.video, source));
        resources.encoders.push_back(std::make_unique<sv_it::FakeAnnexBEncoder>(config.video, recorder));
    }
    resources.sensor = std::make_unique<sv::SimulatedSensorSource>(42);
    sv::SystemClock clock;
    sv::StatusBoard board;
    {
        sv::Session session(config, "itnet", std::move(resources), clock, board);
        bool finished = false;
        ASSERT_NO_THROW(finished = sv_it::run_until_finished(session, std::chrono::milliseconds(60'000)));
        ASSERT_TRUE(finished);
    }

    const sv::StatusSnapshot report = board.next_report(clock.utc_now());
    const std::string text = sv::status_json(report);
    EXPECT_EQ(text.find(".part"), std::string::npos);
    Json j;
    ASSERT_NO_THROW(j = Json::parse(text));
    ASSERT_NO_FATAL_FAILURE(expect_status_schema(j));
    EXPECT_EQ(j.at("status_seq"), report.status_seq);
    const std::string generated = j.at("generated_at").get<std::string>();
    EXPECT_TRUE(!generated.empty() && generated.back() == 'Z') << generated;
    SV_METRIC("saved_files", j.at("saved_files").size());
    SV_METRIC("status_seq", report.status_seq);
    EXPECT_EQ(j.at("sync_status").at("expected_sets"), 30);
    EXPECT_EQ(j.at("sync_status").at("sync_basis"), "simulation");
    ASSERT_FALSE(j.at("saved_files").empty());
    for (const auto& file : j.at("saved_files")) {
        const std::string path = file.at("path").get<std::string>();
        SCOPED_TRACE(path);
        const fs::path full = config.out / path;
        ASSERT_TRUE(fs::is_regular_file(full)) << "saved_files paths are relative to the output root";
        EXPECT_EQ(file.at("bytes").get<std::uint64_t>(), static_cast<std::uint64_t>(fs::file_size(full)));
        EXPECT_EQ(file.at("run_id"), "itnet");
        const auto segment = sv_it::committed_segment_id(full.parent_path().filename().string());
        ASSERT_TRUE(segment.has_value()) << "file must live in a committed segment directory";
        EXPECT_EQ(file.at("segment_id").get<std::uint64_t>(), *segment);
    }
    const sv::StatusSnapshot next = board.next_report(clock.utc_now());
    EXPECT_GT(next.status_seq, report.status_seq) << "status_seq is monotone per outgoing message";
}

}  // namespace
