// TCP 自定义分帧协议实现。
// 该文件负责按 4 字节长度头编解码 UTF-8 JSON 包体，
// 并提供传输层心跳帧的构造与识别。
#include "local_mcp/transport/TcpFraming.h"

#include <arpa/inet.h>

#include <cstring>

namespace local_mcp::transport {
namespace {

constexpr char kHeartbeatPayload[] = "{\"transport\":\"heartbeat\"}";

}  // namespace

std::string BuildHeartbeatPayload() {
    return kHeartbeatPayload;
}

bool IsHeartbeatPayload(const std::string& payload) {
    return payload == kHeartbeatPayload;
}

bool BuildFrame(const std::string& payload,
                std::string& frame,
                std::string& error_message) {
    frame.clear();
    if (payload.size() > kMaxFramePayloadSize) {
        error_message = "TCP frame payload exceeds maximum allowed size.";
        return false;
    }

    const uint32_t network_size = htonl(static_cast<uint32_t>(payload.size()));
    frame.resize(kFrameHeaderSize);
    std::memcpy(frame.data(), &network_size, sizeof(network_size));
    frame += payload;
    return true;
}

bool TryExtractFrame(std::string& buffer,
                     std::string& payload,
                     bool& has_frame,
                     std::string& error_message) {
    has_frame = false;
    payload.clear();
    if (buffer.size() < kFrameHeaderSize) {
        return true;
    }

    uint32_t network_size = 0;
    std::memcpy(&network_size, buffer.data(), sizeof(network_size));
    const uint32_t payload_size = ntohl(network_size);
    if (payload_size > kMaxFramePayloadSize) {
        error_message = "TCP frame payload length is invalid.";
        return false;
    }

    const size_t total_size =
        kFrameHeaderSize + static_cast<size_t>(payload_size);
    if (buffer.size() < total_size) {
        return true;
    }

    payload = buffer.substr(kFrameHeaderSize, payload_size);
    buffer.erase(0, total_size);
    has_frame = true;
    return true;
}

}  // namespace local_mcp::transport
