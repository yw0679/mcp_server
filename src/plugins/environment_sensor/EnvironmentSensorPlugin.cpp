// 环境传感器插件实现。
// 该文件负责通过 Linux i2c-dev 在用户态访问 SHT3x 传感器，
// 并把温湿度采集和阈值告警封装成 MCP 工具。
#include "local_mcp/plugins/environment_sensor/EnvironmentSensorPlugin.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <iomanip>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <linux/i2c-dev.h>
#include <sys/ioctl.h>
#include <unistd.h>

using json = nlohmann::json;

namespace local_mcp::plugins::environment_sensor {
namespace {

constexpr char kMockDataEnv[] = "LOCAL_MCP_SHT3X_MOCK_DATA_HEX";
constexpr char kMockErrorEnv[] = "LOCAL_MCP_SHT3X_MOCK_ERROR";
constexpr char kDefaultDevicePath[] = "/dev/i2c-3";
constexpr int kDefaultProbeAddresses[] = {0x44, 0x45};
constexpr std::array<uint8_t, 2> kMeasureCommand = {0x24, 0x00};
constexpr int kMeasurementDelayMs = 20;
constexpr double kMinTemperatureC = -40.0;
constexpr double kMaxTemperatureC = 125.0;
constexpr double kMinHumidityPct = 0.0;
constexpr double kMaxHumidityPct = 100.0;
constexpr double kDefaultAlertTemperatureMinC = 18.0;
constexpr double kDefaultAlertTemperatureMaxC = 28.0;
constexpr double kDefaultAlertHumidityMinPct = 30.0;
constexpr double kDefaultAlertHumidityMaxPct = 70.0;

struct SensorRequest {
    std::string device_path = kDefaultDevicePath;
    std::optional<int> address;
};

struct AlertThresholds {
    double temperature_min_c = kDefaultAlertTemperatureMinC;
    double temperature_max_c = kDefaultAlertTemperatureMaxC;
    double humidity_min_pct = kDefaultAlertHumidityMinPct;
    double humidity_max_pct = kDefaultAlertHumidityMaxPct;
};

struct SensorMeasurement {
    std::string device_path;
    int address = 0;
    bool address_probed = false;
    double temperature_c = 0.0;
    double humidity_pct = 0.0;
    std::array<uint8_t, 6> frame {};
};

struct SensorError {
    std::string code;
    std::string message;
    std::string step;
    int errno_value = 0;
    json details = json::object();
};

json BuildObjectSchema(const json& properties,
                       const json& required = json::array()) {
    json schema = {
        {"type", "object"},
        {"properties", properties}
    };
    if (!required.empty()) {
        schema["required"] = required;
    }
    return schema;
}

std::string CurrentIsoTimestamp() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t now_time = std::chrono::system_clock::to_time_t(now);
    char buffer[32];
    std::tm utc_time {};
    gmtime_r(&now_time, &utc_time);
    if (std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &utc_time) == 0U) {
        return "";
    }
    return buffer;
}

std::string FormatAddress(int address) {
    std::ostringstream oss;
    oss << "0x" << std::hex << std::nouppercase << std::setw(2) << std::setfill('0')
        << address;
    return oss.str();
}

std::string FormatFrameHex(const std::array<uint8_t, 6>& frame) {
    std::ostringstream oss;
    oss << std::hex << std::nouppercase << std::setfill('0');
    for (size_t i = 0; i < frame.size(); ++i) {
        if (i != 0U) {
            oss << ' ';
        }
        oss << std::setw(2) << static_cast<int>(frame[i]);
    }
    return oss.str();
}

json BuildSensorDescriptor(const SensorRequest& request,
                           const std::optional<SensorMeasurement>& measurement =
                               std::nullopt) {
    json sensor = {
        {"type", "SHT30/SHT31-compatible"},
        {"bus_device", request.device_path},
        {"measurement_command", "0x2400"}
    };
    if (request.address.has_value()) {
        sensor["requested_address"] = FormatAddress(*request.address);
        sensor["requested_address_decimal"] = *request.address;
    } else {
        sensor["requested_address"] = "auto";
        sensor["probe_candidates"] = json::array(
            {FormatAddress(kDefaultProbeAddresses[0]), FormatAddress(kDefaultProbeAddresses[1])});
    }
    if (measurement.has_value()) {
        sensor["address"] = FormatAddress(measurement->address);
        sensor["address_decimal"] = measurement->address;
        sensor["address_probed"] = measurement->address_probed;
    }
    return sensor;
}

ToolCallResult BuildErrorResult(const SensorRequest& request,
                                const SensorError& error) {
    ToolCallResult result;
    result.is_error = true;
    json payload = {
        {"ok", false},
        {"timestamp", CurrentIsoTimestamp()},
        {"sensor", BuildSensorDescriptor(request)},
        {"error", {
            {"code", error.code},
            {"message", error.message},
            {"step", error.step}
        }}
    };
    if (error.errno_value != 0) {
        payload["error"]["errno"] = error.errno_value;
        payload["error"]["errno_message"] = std::strerror(error.errno_value);
    }
    if (!error.details.empty()) {
        payload["error"]["details"] = error.details;
    }
    result.text = payload.dump(2);
    return result;
}

bool ParseAddressText(const std::string& text,
                      int& address) {
    if (text.empty()) {
        return false;
    }

    size_t parsed = 0;
    int base = 10;
    if (text.size() > 2U && text[0] == '0' &&
        (text[1] == 'x' || text[1] == 'X')) {
        base = 16;
    }
    try {
        const long value = std::stol(text, &parsed, base);
        if (parsed != text.size()) {
            return false;
        }
        address = static_cast<int>(value);
        return true;
    } catch (...) {
        return false;
    }
}

bool ParseAddressArgument(const json& arguments,
                          std::optional<int>& address,
                          ToolCallResult& result) {
    address.reset();
    if (!arguments.contains("address")) {
        return true;
    }

    int parsed_address = 0;
    if (arguments["address"].is_number_integer()) {
        parsed_address = arguments["address"].get<int>();
    } else if (arguments["address"].is_string()) {
        if (!ParseAddressText(arguments["address"].get<std::string>(), parsed_address)) {
            result.is_error = true;
            result.text = "参数错误: address 必须是十进制整数或 0x 开头的十六进制字符串。";
            return false;
        }
    } else {
        result.is_error = true;
        result.text = "参数错误: address 必须是整数或字符串。";
        return false;
    }

    if (parsed_address < 0x03 || parsed_address > 0x77) {
        result.is_error = true;
        result.text = "参数错误: address 必须在 0x03 到 0x77 之间。";
        return false;
    }
    address = parsed_address;
    return true;
}

bool ParseSensorRequest(const json& arguments,
                        SensorRequest& request,
                        ToolCallResult& result) {
    request = SensorRequest{};
    if (arguments.contains("device")) {
        if (!arguments["device"].is_string()) {
            result.is_error = true;
            result.text = "参数错误: device 必须是字符串。";
            return false;
        }
        request.device_path = arguments["device"].get<std::string>();
        if (request.device_path.empty()) {
            result.is_error = true;
            result.text = "参数错误: device 不能为空。";
            return false;
        }
    }
    return ParseAddressArgument(arguments, request.address, result);
}

bool ParseThresholdValue(const json& thresholds_json,
                         const char* key,
                         double& output,
                         ToolCallResult& result) {
    if (!thresholds_json.contains(key)) {
        return true;
    }
    if (!thresholds_json[key].is_number()) {
        result.is_error = true;
        result.text = std::string("参数错误: thresholds.") + key + " 必须是数字。";
        return false;
    }
    output = thresholds_json[key].get<double>();
    return true;
}

bool ParseAlertThresholds(const json& arguments,
                          AlertThresholds& thresholds,
                          ToolCallResult& result) {
    thresholds = AlertThresholds{};
    if (!arguments.contains("thresholds")) {
        return true;
    }
    if (!arguments["thresholds"].is_object()) {
        result.is_error = true;
        result.text = "参数错误: thresholds 必须是 JSON object。";
        return false;
    }

    const json& thresholds_json = arguments["thresholds"];
    if (!ParseThresholdValue(thresholds_json, "temperature_min_c", thresholds.temperature_min_c, result) ||
        !ParseThresholdValue(thresholds_json, "temperature_max_c", thresholds.temperature_max_c, result) ||
        !ParseThresholdValue(thresholds_json, "humidity_min_pct", thresholds.humidity_min_pct, result) ||
        !ParseThresholdValue(thresholds_json, "humidity_max_pct", thresholds.humidity_max_pct, result)) {
        return false;
    }

    if (thresholds.temperature_min_c > thresholds.temperature_max_c) {
        result.is_error = true;
        result.text = "参数错误: temperature_min_c 不能大于 temperature_max_c。";
        return false;
    }
    if (thresholds.humidity_min_pct > thresholds.humidity_max_pct) {
        result.is_error = true;
        result.text = "参数错误: humidity_min_pct 不能大于 humidity_max_pct。";
        return false;
    }
    return true;
}

uint8_t ComputeCrc8(const uint8_t* data,
                    size_t length) {
    uint8_t crc = 0xFF;
    for (size_t i = 0; i < length; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            const bool msb_set = (crc & 0x80U) != 0U;
            crc = static_cast<uint8_t>(crc << 1U);
            if (msb_set) {
                crc ^= 0x31U;
            }
        }
    }
    return crc;
}

bool ValidateFrameCrc(const std::array<uint8_t, 6>& frame,
                      SensorError& error) {
    const uint8_t temperature_crc = ComputeCrc8(frame.data(), 2U);
    if (temperature_crc != frame[2]) {
        error = {
            "CRC_MISMATCH",
            "温度数据 CRC 校验失败。",
            "crc",
            0,
            {
                {"segment", "temperature"},
                {"expected_crc", temperature_crc},
                {"actual_crc", frame[2]}
            }
        };
        return false;
    }

    const uint8_t humidity_crc = ComputeCrc8(frame.data() + 3U, 2U);
    if (humidity_crc != frame[5]) {
        error = {
            "CRC_MISMATCH",
            "湿度数据 CRC 校验失败。",
            "crc",
            0,
            {
                {"segment", "humidity"},
                {"expected_crc", humidity_crc},
                {"actual_crc", frame[5]}
            }
        };
        return false;
    }
    return true;
}

double ConvertTemperatureC(const std::array<uint8_t, 6>& frame) {
    const uint16_t raw = static_cast<uint16_t>(frame[0] << 8U) | frame[1];
    return -45.0 + 175.0 * static_cast<double>(raw) / 65535.0;
}

double ConvertHumidityPct(const std::array<uint8_t, 6>& frame) {
    const uint16_t raw = static_cast<uint16_t>(frame[3] << 8U) | frame[4];
    return 100.0 * static_cast<double>(raw) / 65535.0;
}

bool ValidateMeasurementRange(const SensorMeasurement& measurement,
                              SensorError& error) {
    if (measurement.temperature_c < kMinTemperatureC ||
        measurement.temperature_c > kMaxTemperatureC) {
        error = {
            "DATA_OUT_OF_RANGE",
            "温度换算结果超出 SHT3x 量程。",
            "convert",
            0,
            {
                {"temperature_c", measurement.temperature_c},
                {"min_temperature_c", kMinTemperatureC},
                {"max_temperature_c", kMaxTemperatureC}
            }
        };
        return false;
    }
    if (measurement.humidity_pct < kMinHumidityPct ||
        measurement.humidity_pct > kMaxHumidityPct) {
        error = {
            "DATA_OUT_OF_RANGE",
            "湿度换算结果超出 0% 到 100% 范围。",
            "convert",
            0,
            {
                {"humidity_pct", measurement.humidity_pct},
                {"min_humidity_pct", kMinHumidityPct},
                {"max_humidity_pct", kMaxHumidityPct}
            }
        };
        return false;
    }
    return true;
}

bool ParseMockFrame(const std::string& text,
                    std::array<uint8_t, 6>& frame,
                    SensorError& error) {
    std::string compact;
    compact.reserve(text.size());
    for (const char ch : text) {
        if (std::isxdigit(static_cast<unsigned char>(ch)) != 0) {
            compact.push_back(ch);
        }
    }
    if (compact.size() != 12U) {
        error = {
            "MOCK_DATA_INVALID",
            "LOCAL_MCP_SHT3X_MOCK_DATA_HEX 必须对应 6 字节十六进制数据。",
            "mock"
        };
        return false;
    }

    for (size_t i = 0; i < frame.size(); ++i) {
        int byte_value = 0;
        if (!ParseAddressText("0x" + compact.substr(i * 2U, 2U), byte_value)) {
            error = {
                "MOCK_DATA_INVALID",
                "LOCAL_MCP_SHT3X_MOCK_DATA_HEX 包含非法十六进制字符。",
                "mock"
            };
            return false;
        }
        frame[i] = static_cast<uint8_t>(byte_value);
    }
    return true;
}

std::optional<SensorError> BuildMockError(const std::string& code,
                                          const SensorRequest& request) {
    if (code == "I2C_DEVICE_NOT_FOUND") {
        return SensorError{
            code,
            "测试模拟: 无法打开 I2C 设备文件。",
            "open",
            ENOENT,
            {{"device", request.device_path}}
        };
    }
    if (code == "SENSOR_NO_RESPONSE") {
        return SensorError{
            code,
            "测试模拟: 传感器未响应测量命令。",
            "measure",
            ENXIO,
            {{"device", request.device_path}}
        };
    }
    if (code == "DATA_OUT_OF_RANGE") {
        return SensorError{
            code,
            "测试模拟: 传感器返回了越界数据。",
            "convert"
        };
    }
    if (code == "CRC_MISMATCH") {
        return SensorError{
            code,
            "测试模拟: 传感器返回了 CRC 错误帧。",
            "crc"
        };
    }
    return std::nullopt;
}

bool LoadMeasurementFromMock(const SensorRequest& request,
                             SensorMeasurement& measurement,
                             SensorError& error) {
    const char* mock_error = std::getenv(kMockErrorEnv);
    if (mock_error != nullptr && *mock_error != '\0') {
        const auto mocked = BuildMockError(mock_error, request);
        if (!mocked.has_value()) {
            error = {
                "MOCK_ERROR_INVALID",
                std::string("未支持的模拟错误码: ") + mock_error,
                "mock"
            };
        } else {
            error = *mocked;
        }
        return false;
    }

    const char* mock_frame_text = std::getenv(kMockDataEnv);
    if (mock_frame_text == nullptr || *mock_frame_text == '\0') {
        return false;
    }

    measurement = SensorMeasurement{};
    measurement.device_path = request.device_path;
    measurement.address = request.address.value_or(kDefaultProbeAddresses[0]);
    measurement.address_probed = !request.address.has_value();
    if (!ParseMockFrame(mock_frame_text, measurement.frame, error) ||
        !ValidateFrameCrc(measurement.frame, error)) {
        return false;
    }

    measurement.temperature_c = ConvertTemperatureC(measurement.frame);
    measurement.humidity_pct = ConvertHumidityPct(measurement.frame);
    return ValidateMeasurementRange(measurement, error);
}

bool OpenI2cDevice(const std::string& device_path,
                   int& fd,
                   SensorError& error) {
    fd = ::open(device_path.c_str(), O_RDWR | O_CLOEXEC);
    if (fd >= 0) {
        return true;
    }

    error = {
        "I2C_DEVICE_NOT_FOUND",
        "无法打开 I2C 设备文件。",
        "open",
        errno,
        {{"device", device_path}}
    };
    return false;
}

bool TryReadFromAddress(int fd,
                        const SensorRequest& request,
                        int address,
                        bool address_probed,
                        SensorMeasurement& measurement,
                        SensorError& error) {
    if (::ioctl(fd, I2C_SLAVE, address) != 0) {
        error = {
            "I2C_TRANSFER_FAILED",
            "设置 I2C 从设备地址失败。",
            "select_slave",
            errno,
            {{"address", FormatAddress(address)}}
        };
        return false;
    }

    if (::write(fd, kMeasureCommand.data(), kMeasureCommand.size()) !=
        static_cast<ssize_t>(kMeasureCommand.size())) {
        error = {
            "SENSOR_NO_RESPONSE",
            "传感器未响应测量命令。",
            "write_command",
            errno,
            {{"address", FormatAddress(address)}}
        };
        return false;
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(kMeasurementDelayMs));

    measurement = SensorMeasurement{};
    measurement.device_path = request.device_path;
    measurement.address = address;
    measurement.address_probed = address_probed;

    const ssize_t bytes_read = ::read(fd, measurement.frame.data(), measurement.frame.size());
    if (bytes_read != static_cast<ssize_t>(measurement.frame.size())) {
        error = {
            "SENSOR_NO_RESPONSE",
            bytes_read < 0 ? "读取传感器数据失败。" : "传感器返回的数据长度不足 6 字节。",
            "read_data",
            bytes_read < 0 ? errno : 0,
            {
                {"address", FormatAddress(address)},
                {"bytes_read", bytes_read < 0 ? 0 : bytes_read}
            }
        };
        return false;
    }

    if (!ValidateFrameCrc(measurement.frame, error)) {
        error.details["address"] = FormatAddress(address);
        return false;
    }

    measurement.temperature_c = ConvertTemperatureC(measurement.frame);
    measurement.humidity_pct = ConvertHumidityPct(measurement.frame);
    if (!ValidateMeasurementRange(measurement, error)) {
        error.details["address"] = FormatAddress(address);
        return false;
    }
    return true;
}

bool ReadMeasurement(const SensorRequest& request,
                     SensorMeasurement& measurement,
                     SensorError& error) {
    if (LoadMeasurementFromMock(request, measurement, error)) {
        return true;
    }
    if (!error.code.empty()) {
        return false;
    }

    int fd = -1;
    if (!OpenI2cDevice(request.device_path, fd, error)) {
        return false;
    }

    const std::vector<int> candidate_addresses = request.address.has_value()
        ? std::vector<int>{*request.address}
        : std::vector<int>{kDefaultProbeAddresses[0], kDefaultProbeAddresses[1]};

    SensorError last_error;
    bool saw_sensor_response = false;
    for (const int address : candidate_addresses) {
        if (TryReadFromAddress(fd,
                               request,
                               address,
                               !request.address.has_value(),
                               measurement,
                               last_error)) {
            ::close(fd);
            return true;
        }
        if (last_error.code == "CRC_MISMATCH" ||
            last_error.code == "DATA_OUT_OF_RANGE") {
            saw_sensor_response = true;
            break;
        }
    }
    ::close(fd);

    if (saw_sensor_response) {
        error = last_error;
        return false;
    }

    if (last_error.code.empty()) {
        error = {
            "SENSOR_NO_RESPONSE",
            "未探测到可用的 SHT3x 传感器。",
            "probe"
        };
        return false;
    }

    if (!request.address.has_value() && last_error.code == "SENSOR_NO_RESPONSE") {
        last_error.step = "probe";
        last_error.message = "已尝试 0x44 和 0x45，但没有探测到可响应的 SHT3x 传感器。";
        last_error.details["tried_addresses"] = json::array(
            {FormatAddress(kDefaultProbeAddresses[0]), FormatAddress(kDefaultProbeAddresses[1])});
    }
    error = last_error;
    return false;
}

json BuildMeasurementPayload(const SensorRequest& request,
                             const SensorMeasurement& measurement) {
    return {
        {"ok", true},
        {"timestamp", CurrentIsoTimestamp()},
        {"sensor", BuildSensorDescriptor(request, measurement)},
        {"measurement", {
            {"temperature_c", measurement.temperature_c},
            {"humidity_pct", measurement.humidity_pct},
            {"raw_frame_hex", FormatFrameHex(measurement.frame)},
            {"crc_valid", true}
        }}
    };
}

ToolCallResult RunGetEnvironmentStatus(const json& arguments) {
    ToolCallResult result;
    SensorRequest request;
    if (!ParseSensorRequest(arguments, request, result)) {
        result.is_error = true;
        return result;
    }

    SensorMeasurement measurement;
    SensorError error;
    if (!ReadMeasurement(request, measurement, error)) {
        return BuildErrorResult(request, error);
    }

    result.text = BuildMeasurementPayload(request, measurement).dump(2);
    return result;
}

ToolCallResult RunGetEnvironmentAlert(const json& arguments) {
    ToolCallResult result;
    SensorRequest request;
    if (!ParseSensorRequest(arguments, request, result)) {
        result.is_error = true;
        return result;
    }

    AlertThresholds thresholds;
    if (!ParseAlertThresholds(arguments, thresholds, result)) {
        result.is_error = true;
        return result;
    }

    SensorMeasurement measurement;
    SensorError error;
    if (!ReadMeasurement(request, measurement, error)) {
        return BuildErrorResult(request, error);
    }

    json alerts = json::array();
    if (measurement.temperature_c < thresholds.temperature_min_c) {
        alerts.push_back({
            {"code", "TEMPERATURE_LOW"},
            {"message", "温度低于告警下限。"},
            {"actual", measurement.temperature_c},
            {"threshold", thresholds.temperature_min_c}
        });
    }
    if (measurement.temperature_c > thresholds.temperature_max_c) {
        alerts.push_back({
            {"code", "TEMPERATURE_HIGH"},
            {"message", "温度高于告警上限。"},
            {"actual", measurement.temperature_c},
            {"threshold", thresholds.temperature_max_c}
        });
    }
    if (measurement.humidity_pct < thresholds.humidity_min_pct) {
        alerts.push_back({
            {"code", "HUMIDITY_LOW"},
            {"message", "湿度低于告警下限。"},
            {"actual", measurement.humidity_pct},
            {"threshold", thresholds.humidity_min_pct}
        });
    }
    if (measurement.humidity_pct > thresholds.humidity_max_pct) {
        alerts.push_back({
            {"code", "HUMIDITY_HIGH"},
            {"message", "湿度高于告警上限。"},
            {"actual", measurement.humidity_pct},
            {"threshold", thresholds.humidity_max_pct}
        });
    }

    json payload = BuildMeasurementPayload(request, measurement);
    payload["thresholds"] = {
        {"temperature_min_c", thresholds.temperature_min_c},
        {"temperature_max_c", thresholds.temperature_max_c},
        {"humidity_min_pct", thresholds.humidity_min_pct},
        {"humidity_max_pct", thresholds.humidity_max_pct}
    };
    payload["alerts"] = alerts;
    payload["overall_status"] = alerts.empty() ? "normal" : "alert";
    result.text = payload.dump(2);
    return result;
}

}  // namespace

std::vector<ToolDefinition> EnvironmentSensorPlugin::ListTools() const {
    return {
        {
            "get_environment_status",
            "读取 SHT30/SHT31 I2C 温湿度传感器的当前环境状态，支持自动探测 0x44/0x45 地址并返回结构化 JSON。",
            BuildObjectSchema(
                {
                    {"device", {
                        {"type", "string"},
                        {"description", "I2C 设备文件路径，默认 /dev/i2c-3"}
                    }},
                    {"address", {
                        {"type", json::array({"integer", "string"})},
                        {"description", "可选传感器地址，支持十进制整数或 0x44 形式字符串；缺省时自动探测 0x44/0x45"}
                    }}
                }),
            "environment_sensor",
            {"sensor", "i2c", "sht30", "sht31", "temperature", "humidity"}
        },
        {
            "get_environment_alert",
            "读取环境状态并按阈值判断温湿度告警，适合做边缘设备环境巡检和远程预警。",
            BuildObjectSchema(
                {
                    {"device", {
                        {"type", "string"},
                        {"description", "I2C 设备文件路径，默认 /dev/i2c-3"}
                    }},
                    {"address", {
                        {"type", json::array({"integer", "string"})},
                        {"description", "可选传感器地址，支持十进制整数或 0x44 形式字符串；缺省时自动探测 0x44/0x45"}
                    }},
                    {"thresholds", {
                        {"type", "object"},
                        {"description", "可选告警阈值对象，支持 temperature_min_c、temperature_max_c、humidity_min_pct、humidity_max_pct"}
                    }}
                }),
            "environment_sensor",
            {"sensor", "i2c", "alert", "temperature", "humidity", "edge"}
        }
    };
}

bool EnvironmentSensorPlugin::CallTool(const std::string& name,
                                       const json& arguments,
                                       ToolCallResult& result) const {
    if (name == "get_environment_status") {
        result = RunGetEnvironmentStatus(arguments);
        return true;
    }
    if (name == "get_environment_alert") {
        result = RunGetEnvironmentAlert(arguments);
        return true;
    }
    return false;
}

}  // namespace local_mcp::plugins::environment_sensor
