# local_mcp

`local_mcp` 是一个面向嵌入式 Linux 场景的 MCP 设备侧中间件。它现在收敛成“真实设备 MCP Server + 语义检索代理”两层：下层在板子上暴露标准化设备工具，上层对模型只暴露稳定的 3 个工具入口，用来降低全量工具暴露带来的 token 消耗和误调用概率。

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
          | MCP (stdio)
          v
 semantic_proxy_stdio
          |
          | MCP (stdio / HTTP)
          v
  local_mcp device server
          |
          +-- device_status plugin
          +-- device_config plugin
          +-- environment_sensor plugin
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
- `get_environment_status`
  通过 Linux `i2c-dev` 读取 SHT30/SHT31 温湿度传感器状态
- `get_environment_alert`
  按阈值判断环境温湿度是否告警

### 4. 语义检索模块

- `ToolSemanticSelector` 用于在工具数量增加后缩小候选工具范围
- `semantic_proxy_stdio` 对上固定只暴露 `discover_tools`、`execute_tool`、`refresh_tool_index`
- 依赖兼容 OpenAI 的 embedding 服务构建工具向量索引与查询向量

## 目录说明

- `apps/server_stdio`
  stdio MCP Server
- `apps/server_http`
  HTTP MCP Server
- `apps/chat_cli`
  基于 stdio 的本地调试 CLI
- `apps/proxy_stdio`
  面向模型的 stdio 语义检索代理
- `src/core`
  启动辅助、动态插件加载、注册中心
- `src/mcp`
  MCP / JSON-RPC 请求处理
- `src/plugins`
  设备工具、文件工具和运维辅助插件
- `src/agent`
  语义检索模块
- `src/proxy`
  语义代理、下游 MCP 适配和启动参数解析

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
- `semantic_proxy_stdio`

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

### 4. 启动语义检索代理

```bash
./build/apps/proxy_stdio/semantic_proxy_stdio \
  --downstream-transport=stdio \
  --downstream-stdio-path=./build/apps/server_stdio/local_mcp_server_stdio \
  --embedding-base-url=http://127.0.0.1:8000 \
  --embedding-model=text-embedding-3-small
```

代理对上只暴露：

- `discover_tools`
- `execute_tool`
- `refresh_tool_index`

代理会优先按下面顺序读取 embedding 配置：

- 命令行参数
- 进程环境变量
- 当前目录下的 `.env.local`

如果你的 `.env.local` 还在沿用旧名字，当前版本也兼容：

- `LOCAL_MCP_LLM_BASE_URL`
- `LOCAL_MCP_LLM_API_KEY`
- `LOCAL_MCP_LLM_EMBEDDING_MODEL`
- `LOCAL_MCP_LLM_MODEL`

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
- `--env-file=/path/to/.env.local`
- `--downstream-transport=stdio|http`
- `--downstream-stdio-path=/path/to/local_mcp_server_stdio`
- `--downstream-http-url=http://127.0.0.1:3000/mcp`

## SHT3x 环境传感器插件

项目内置了一个 `environment_sensor` 动态插件，面向香橙派等 ARM64 Linux 板端场景，
通过挂载的 `/dev/i2c-*` 设备文件访问 SHT30/SHT31 传感器。

工具：

- `get_environment_status`
- `get_environment_alert`

工具默认读取 `/dev/i2c-1`，并自动探测 `0x44` / `0x45` 地址。
如果要在容器里运行，需要把板端 I2C 设备透传给容器，例如：

```bash
docker run --rm -it \
  --device /dev/i2c-1:/dev/i2c-1 \
  your-image
```

## 交叉编译示例

仓库提供了一个最小的 `aarch64` toolchain 示例：

```bash
cmake -S . -B build-aarch64 \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/aarch64-linux-gnu.cmake
cmake --build build-aarch64
```

## 演示方式

- 本地调试：直接使用 `chat_cli` 走 `stdio`
- 真实演示：可让 Cherry Studio 先接 `semantic_proxy_stdio`，再由代理路由到底层设备 server

## 测试覆盖

当前 CTest 会覆盖这些关键路径：

- MCP 请求处理
- 配置解析
- 设备配置管理工具
- 设备状态采集工具
- 语义检索配置校验
- 语义代理协议与透传链路
- stdio / HTTP smoke test
