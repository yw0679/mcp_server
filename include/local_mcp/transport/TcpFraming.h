// TCP 自定义分帧协议辅助接口。
// 该头文件定义 4 字节长度头 + UTF-8 JSON 包体的编解码能力，
// 并提供心跳帧识别与构造逻辑。
#ifndef LOCAL_MCP_TRANSPORT_TCP_FRAMING_H
#define LOCAL_MCP_TRANSPORT_TCP_FRAMING_H

#include <cstddef>
#include <cstdint>
#include <string>

namespace local_mcp::transport {

constexpr size_t kFrameHeaderSize = 4U;
constexpr uint32_t kMaxFramePayloadSize = 4U * 1024U * 1024U;

std::string BuildHeartbeatPayload();

bool IsHeartbeatPayload(const std::string& payload);

bool BuildFrame(const std::string& payload,
                std::string& frame,
                std::string& error_message);

bool TryExtractFrame(std::string& buffer,
                     std::string& payload,
                     bool& has_frame,
                     std::string& error_message);

}  // namespace local_mcp::transport

#endif
