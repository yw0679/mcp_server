# local_mcp

`local_mcp` 是一个面向嵌入式 Linux 场景的 MCP 设备侧中间件。它在板子上提供标准化的 MCP Server，对上让 AI 通过 `stdio` 或 `HTTP` 调用设备工具，对下通过动态插件扩展状态采集、配置管理和诊断能力。

项目当前主线收敛到五个模块：

- `MCP Server` 实现
- `stdio/http` 多传输层
- 动态插件系统
- 设备工具
- 语义检索模块

## 架构概览

```text
Cherry Studio / AI / 上位机
          |
          | MCP (stdio / HTTP)
          v
   local_mcp server
          |
          +-- device_status plugin
          +-- device_config plugin
          +-- filesystem plugin
          +-- tool_inventory plugin
```

## 核心能力

### 1. MCP Server

- 实现 `initialize`、`tools/list`、`tools/call` 等核心协议方法
- `stdio` 适合本地联调和桌面 MCP 工具接入
- `HTTP` 适合作为板子上的正式服务入口

### 2. 动态插件系统

- 基于 `dlopen/dlsym` 动态扫描并加载 `.so` 插件
- 工具按统一 `ToolPlugin` 接口注册、发现和调用
- 可以把设备能力和运维辅助能力分层管理

### 3. 设备工具

- `get_device_status`
  采集 CPU、内存、磁盘、网络、进程和版本摘要
- `get_device_config`
  读取当前设备配置
- `validate_device_config`
  校验候选配置是否合法
- `apply_device_config`
  校验通过后写入并应用配置

### 4. 语义检索模块

- `ToolSemanticSelector` 用于在工具数量增加后缩小候选工具范围
- 依赖兼容 OpenAI 的 embedding 服务构建工具向量索引与查询向量

## 目录说明

- `apps/server_stdio`
  stdio MCP Server
- `apps/server_http`
  HTTP MCP Server
- `apps/chat_cli`
  基于 stdio 的本地调试 CLI
- `src/core`
  启动辅助、动态插件加载、注册中心
- `src/mcp`
  MCP / JSON-RPC 请求处理
- `src/plugins`
  设备工具、文件工具和运维辅助插件
- `src/agent`
  语义检索模块

## 快速构建

```bash
cmake -S . -B build
cmake --build build
ctest --test-dir build
```

默认会构建：

- `local_mcp_server_stdio`
- `local_mcp_server_http`
- `local_mcp_chat_cli`

## 运行示例

### 1. 本地调试

```bash
./build/apps/chat_cli/local_mcp_chat_cli
```

调试 CLI 支持：

- `tools`
- `call <tool_name> <json_arguments>`

### 2. 启动 stdio server

```bash
./build/apps/server_stdio/local_mcp_server_stdio --config=./config/device-config.example.json
```

### 3. 启动 HTTP server

```bash
./build/apps/server_http/local_mcp_server_http --config=./config/device-config.example.json
```

健康检查：

```bash
curl http://127.0.0.1:3000/healthz
```

## 轻量部署

这个项目默认按“板子上直接编译运行”或“交叉编译后拷贝运行”设计，不要求先做重型安装包。最小运行目录约定如下：

- `bin/`
- `plugins/`
- `config/`

常用参数：

- `--config=/path/to/config.json`
- `--plugins-dir=/path/to/plugins`
- `--dump-tools-json`
- `--version`

## 交叉编译示例

仓库提供了一个最小的 `aarch64` toolchain 示例：

```bash
cmake -S . -B build-aarch64 \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/aarch64-linux-gnu.cmake
cmake --build build-aarch64
```

## 演示方式

- 本地调试：直接使用 `chat_cli` 走 `stdio`
- 远程演示：可使用 Cherry Studio 等支持 MCP 的工具接入 `stdio` 或 `HTTP` server

## 测试覆盖

当前 CTest 会覆盖这些关键路径：

- MCP 请求处理
- 配置解析
- 设备配置管理工具
- 设备状态采集工具
- 语义检索配置校验
- stdio / HTTP smoke test
