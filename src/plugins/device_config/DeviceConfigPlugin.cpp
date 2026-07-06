// 设备配置插件实现。
// 该文件负责从约定路径读取配置、校验候选 JSON，并在校验通过后原子写回，
// 让上位 AI 可以对设备配置做受控管理。
#include "local_mcp/plugins/device_config/DeviceConfigPlugin.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace local_mcp::plugins::device_config {
namespace {

constexpr char kConfigPathEnv[] = "LOCAL_MCP_DEVICE_CONFIG_PATH";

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

std::string ResolveConfigPath() {
    const char* env = std::getenv(kConfigPathEnv);
    if (env != nullptr && *env != '\0') {
        return env;
    }
    return LOCAL_MCP_DEFAULT_CONFIG_PATH;
}

bool LoadConfigFile(const fs::path& path,
                    json& config,
                    bool& exists,
                    std::string& error_message) {
    config = json::object();
    exists = fs::exists(path);
    if (!exists) {
        return true;
    }

    std::ifstream input(path);
    if (!input.is_open()) {
        error_message = "无法打开配置文件: " + path.string();
        return false;
    }

    try {
        input >> config;
    } catch (const json::exception& e) {
        error_message = std::string("配置文件 JSON 解析失败: ") + e.what();
        return false;
    }
    if (!config.is_object()) {
        error_message = "配置文件根节点必须是 JSON object。";
        return false;
    }
    return true;
}

void ValidateDeviceConfig(const json& config, std::vector<std::string>& issues) {
    issues.clear();
    if (!config.is_object()) {
        issues.push_back("config 根节点必须是 JSON object。");
        return;
    }

    if (config.contains("device_id")) {
        if (!config["device_id"].is_string() || config["device_id"].get<std::string>().empty()) {
            issues.push_back("device_id 必须是非空字符串。");
        }
    }
    if (config.contains("report_interval_sec")) {
        if (!config["report_interval_sec"].is_number_integer()) {
            issues.push_back("report_interval_sec 必须是整数。");
        } else {
            const int value = config["report_interval_sec"].get<int>();
            if (value <= 0 || value > 86400) {
                issues.push_back("report_interval_sec 必须在 1 到 86400 之间。");
            }
        }
    }
    if (config.contains("log_level")) {
        if (!config["log_level"].is_string()) {
            issues.push_back("log_level 必须是字符串。");
        } else {
            const std::string value = config["log_level"].get<std::string>();
            if (value != "debug" && value != "info" && value != "warn" && value != "error") {
                issues.push_back("log_level 只能是 debug、info、warn 或 error。");
            }
        }
    }
    if (config.contains("network")) {
        if (!config["network"].is_object()) {
            issues.push_back("network 必须是 object。");
        } else {
            const auto& network = config["network"];
            if (network.contains("hostname") && !network["hostname"].is_string()) {
                issues.push_back("network.hostname 必须是字符串。");
            }
            if (network.contains("port")) {
                if (!network["port"].is_number_integer()) {
                    issues.push_back("network.port 必须是整数。");
                } else {
                    const int port = network["port"].get<int>();
                    if (port <= 0 || port > 65535) {
                        issues.push_back("network.port 必须在 1 到 65535 之间。");
                    }
                }
            }
        }
    }
    if (config.contains("features")) {
        if (!config["features"].is_object()) {
            issues.push_back("features 必须是 object。");
        } else {
            for (auto it = config["features"].begin(); it != config["features"].end(); ++it) {
                if (!it.value().is_boolean()) {
                    issues.push_back("features." + it.key() + " 必须是布尔值。");
                }
            }
        }
    }
}

json BuildValidationPayload(const fs::path& path,
                            const json& config,
                            const std::vector<std::string>& issues) {
    return {
        {"path", path.string()},
        {"valid", issues.empty()},
        {"issues", issues},
        {"config", config}
    };
}

bool ParseConfigArgument(const json& arguments,
                         json& config,
                         ToolCallResult& result) {
    if (!arguments.contains("config") || !arguments["config"].is_object()) {
        result.is_error = true;
        result.text = "参数错误: config 必须是 JSON object。";
        return false;
    }
    config = arguments["config"];
    return true;
}

ToolCallResult RunGetConfig() {
    ToolCallResult result;
    const fs::path path = ResolveConfigPath();
    json config;
    bool exists = false;
    std::string error_message;
    if (!LoadConfigFile(path, config, exists, error_message)) {
        result.is_error = true;
        result.text = error_message;
        return result;
    }

    result.text = json({
        {"path", path.string()},
        {"exists", exists},
        {"config", config}
    }).dump(2);
    return result;
}

ToolCallResult RunValidateConfig(const json& arguments) {
    ToolCallResult result;
    json config;
    if (!ParseConfigArgument(arguments, config, result)) {
        return result;
    }

    std::vector<std::string> issues;
    ValidateDeviceConfig(config, issues);
    result.text = BuildValidationPayload(ResolveConfigPath(), config, issues).dump(2);
    return result;
}

ToolCallResult RunApplyConfig(const json& arguments) {
    ToolCallResult result;
    json config;
    if (!ParseConfigArgument(arguments, config, result)) {
        return result;
    }

    std::vector<std::string> issues;
    ValidateDeviceConfig(config, issues);
    const fs::path path = ResolveConfigPath();
    if (!issues.empty()) {
        result.is_error = true;
        result.text = BuildValidationPayload(path, config, issues).dump(2);
        return result;
    }

    std::error_code ec;
    if (!path.parent_path().empty()) {
        fs::create_directories(path.parent_path(), ec);
        if (ec) {
            result.is_error = true;
            result.text = "创建配置目录失败: " + ec.message();
            return result;
        }
    }

    const fs::path temp_path = path.string() + ".tmp";
    std::ofstream output(temp_path, std::ios::trunc);
    if (!output.is_open()) {
        result.is_error = true;
        result.text = "无法写入临时配置文件: " + temp_path.string();
        return result;
    }
    output << config.dump(2) << "\n";
    output.close();
    if (!output) {
        result.is_error = true;
        result.text = "写入配置文件失败: " + temp_path.string();
        return result;
    }

    fs::rename(temp_path, path, ec);
    if (ec) {
        fs::remove(temp_path, ec);
        result.is_error = true;
        result.text = "原子替换配置文件失败。";
        return result;
    }

    result.text = json({
        {"path", path.string()},
        {"applied", true},
        {"config", config}
    }).dump(2);
    return result;
}

}  // namespace

std::vector<ToolDefinition> DeviceConfigPlugin::ListTools() const {
    return {
        {
            "get_device_config",
            "读取当前设备配置文件和生效内容，适合让 AI 先了解板子配置现状。",
            BuildObjectSchema(json::object()),
            "device_config",
            {"config", "device", "read", "board", "settings"}
        },
        {
            "validate_device_config",
            "校验候选设备配置的结构和关键字段是否合法，但不会真正写入文件。",
            BuildObjectSchema(
                {
                    {"config", {
                        {"type", "object"},
                        {"description", "待校验的设备配置对象"}
                    }}
                },
                json::array({"config"})),
            "device_config",
            {"config", "validate", "device", "settings"}
        },
        {
            "apply_device_config",
            "在校验通过后写入设备配置文件，用于应用新的板子配置。",
            BuildObjectSchema(
                {
                    {"config", {
                        {"type", "object"},
                        {"description", "待应用的设备配置对象"}
                    }}
                },
                json::array({"config"})),
            "device_config",
            {"config", "apply", "device", "settings", "board"}
        }
    };
}

bool DeviceConfigPlugin::CallTool(const std::string& name,
                                  const nlohmann::json& arguments,
                                  ToolCallResult& result) const {
    if (name == "get_device_config") {
        result = RunGetConfig();
        return true;
    }
    if (name == "validate_device_config") {
        result = RunValidateConfig(arguments);
        return true;
    }
    if (name == "apply_device_config") {
        result = RunApplyConfig(arguments);
        return true;
    }
    return false;
}

}  // namespace local_mcp::plugins::device_config
