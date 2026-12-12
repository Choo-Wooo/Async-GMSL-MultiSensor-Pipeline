#include "sv/sensor_sources.hpp"

namespace sv {
SimulatedSensorSource::SimulatedSensorSource(std::uint32_t seed) : random_(seed) {}

ReadSensor SimulatedSensorSource::read(std::uint64_t sample_id, std::int64_t target_ns) {
    std::uniform_real_distribution<double> noise(-1.0, 1.0);
    return SensorSample{sample_id, target_ns, 22.5 + noise(random_),
                        45.0 + 3.0 * noise(random_), 9.81 + 0.1 * noise(random_), true};
}
} // namespace sv
