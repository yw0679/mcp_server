// 设备状态插件实现。
// 该文件负责采集 CPU、内存、磁盘、网络和进程摘要，
// 让嵌入式板子的运行态可以通过单个工具返回结构化 JSON 文本。
#include "local_mcp/plugins/device_status/DeviceStatusPlugin.h"

#include <chrono>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <ctime>
#include <algorithm>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <ifaddrs.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <unistd.h>

using json = nlohmann::json;

namespace local_mcp::plugins::device_status {
namespace {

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

bool ParseSectionsArgument(const json& arguments,
                           std::set<std::string>& sections,
                           ToolCallResult& result) {
    static const std::set<std::string> kAllowedSections = {
        "cpu", "memory", "disk", "network", "process", "version"
    };

    sections = kAllowedSections;
    if (!arguments.contains("sections")) {
        return true;
    }
    if (!arguments["sections"].is_array()) {
        result.is_error = true;
        result.text = "参数错误: sections 必须是字符串数组。";
        return false;
    }

    sections.clear();
    for (const auto& item : arguments["sections"]) {
        if (!item.is_string()) {
            result.is_error = true;
            result.text = "参数错误: sections 必须只包含字符串。";
            return false;
        }
        const std::string section = item.get<std::string>();
        if (kAllowedSections.count(section) == 0U) {
            result.is_error = true;
            result.text = "参数错误: sections 包含不支持的分类 " + section + "。";
            return false;
        }
        sections.insert(section);
    }
    if (sections.empty()) {
        sections = kAllowedSections;
    }
    return true;
}

json ReadCpuSection() {
    json section = {
        {"hardware_threads", std::max(1U, std::thread::hardware_concurrency())}
    };

    std::ifstream input("/proc/loadavg");
    if (!input.is_open()) {
        section["error"] = "无法读取 /proc/loadavg。";
        return section;
    }

    double load1 = 0.0;
    double load5 = 0.0;
    double load15 = 0.0;
    std::string runnable;
    input >> load1 >> load5 >> load15 >> runnable;
    if (!input) {
        section["error"] = "解析 /proc/loadavg 失败。";
        return section;
    }

    section["load_average"] = {
        {"1min", load1},
        {"5min", load5},
        {"15min", load15}
    };
    section["scheduler"] = runnable;
    return section;
}

json ReadMemorySection() {
    json section;

    std::ifstream input("/proc/meminfo");
    if (!input.is_open()) {
        section["error"] = "无法读取 /proc/meminfo。";
        return section;
    }

    std::string key;
    long long value = 0;
    std::string unit;
    while (input >> key >> value >> unit) {
        if (!key.empty() && key.back() == ':') {
            key.pop_back();
        }
        if (key == "MemTotal" || key == "MemAvailable" || key == "MemFree") {
            section[key] = value * 1024LL;
        }
    }
    if (section.empty()) {
        section["error"] = "解析 /proc/meminfo 失败。";
    }
    return section;
}

json ReadDiskSection() {
    json section;
    struct statvfs stats {};
    if (::statvfs("/", &stats) != 0) {
        section["error"] = std::string("statvfs(/) 失败: ") + std::strerror(errno);
        return section;
    }

    const unsigned long long block_size = static_cast<unsigned long long>(stats.f_frsize);
    section["mount_point"] = "/";
    section["total_bytes"] = block_size * static_cast<unsigned long long>(stats.f_blocks);
    section["free_bytes"] = block_size * static_cast<unsigned long long>(stats.f_bfree);
    section["available_bytes"] = block_size * static_cast<unsigned long long>(stats.f_bavail);
    return section;
}

json ReadNetworkSection() {
    json interfaces = json::array();

    struct ifaddrs* ifaddr = nullptr;
    if (::getifaddrs(&ifaddr) != 0) {
        return json{{"error", std::string("getifaddrs 失败: ") + std::strerror(errno)}};
    }

    for (struct ifaddrs* entry = ifaddr; entry != nullptr; entry = entry->ifa_next) {
        if (entry->ifa_addr == nullptr || entry->ifa_name == nullptr) {
            continue;
        }

        const int family = entry->ifa_addr->sa_family;
        if (family != AF_INET && family != AF_INET6) {
            continue;
        }

        char host[NI_MAXHOST];
        const int result = ::getnameinfo(
            entry->ifa_addr,
            family == AF_INET ? sizeof(sockaddr_in) : sizeof(sockaddr_in6),
            host,
            sizeof(host),
            nullptr,
            0,
            NI_NUMERICHOST);
        if (result != 0) {
            continue;
        }

        interfaces.push_back({
            {"name", entry->ifa_name},
            {"family", family == AF_INET ? "ipv4" : "ipv6"},
            {"address", host}
        });
    }

    ::freeifaddrs(ifaddr);
    return json{{"interfaces", interfaces}};
}

json ReadProcessSection() {
    json section = {
        {"pid", static_cast<int>(::getpid())},
        {"ppid", static_cast<int>(::getppid())}
    };

    std::error_code ec;
    const auto cwd = std::filesystem::current_path(ec);
    if (!ec) {
        section["cwd"] = cwd.string();
    }

    std::ifstream uptime_input("/proc/uptime");
    double uptime_seconds = 0.0;
    uptime_input >> uptime_seconds;
    if (uptime_input) {
        section["system_uptime_sec"] = uptime_seconds;
    }
    return section;
}

json ReadVersionSection() {
    return {
        {"service", "local_mcp"},
        {"version", LOCAL_MCP_VERSION}
    };
}

ToolCallResult RunGetDeviceStatus(const json& arguments) {
    ToolCallResult result;
    std::set<std::string> sections;
    if (!ParseSectionsArgument(arguments, sections, result)) {
        return result;
    }

    json payload = {
        {"timestamp", CurrentIsoTimestamp()}
    };
    if (sections.count("cpu") > 0U) {
        payload["cpu"] = ReadCpuSection();
    }
    if (sections.count("memory") > 0U) {
        payload["memory"] = ReadMemorySection();
    }
    if (sections.count("disk") > 0U) {
        payload["disk"] = ReadDiskSection();
    }
    if (sections.count("network") > 0U) {
        payload["network"] = ReadNetworkSection();
    }
    if (sections.count("process") > 0U) {
        payload["process"] = ReadProcessSection();
    }
    if (sections.count("version") > 0U) {
        payload["version"] = ReadVersionSection();
    }

    result.text = payload.dump(2);
    return result;
}

}  // namespace

std::vector<ToolDefinition> DeviceStatusPlugin::ListTools() const {
    return {
        {
            "get_device_status",
            "采集嵌入式 Linux 设备的 CPU、内存、磁盘、网络、进程和版本摘要，适合做板子运行态巡检。",
            BuildObjectSchema(
                {
                    {"sections", {
                        {"type", "array"},
                        {"description", "可选返回分类，支持 cpu、memory、disk、network、process、version"},
                        {"items", {{"type", "string"}}}
                    }}
                }),
            "device_status",
            {"board", "device", "status", "cpu", "memory", "network", "disk"}
        }
    };
}

bool DeviceStatusPlugin::CallTool(const std::string& name,
                                  const nlohmann::json& arguments,
                                  ToolCallResult& result) const {
    if (name == "get_device_status") {
        result = RunGetDeviceStatus(arguments);
        return true;
    }
    return false;
}

}  // namespace local_mcp::plugins::device_status
