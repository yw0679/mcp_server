# local_mcp

面向嵌入式 Linux 的 C++17 MCP 设备能力中间件。

项目运行在 Orange Pi 5 等 Linux 板卡上，将设备状态、配置文件、文件系统和 I2C 传感器封装为统一的 MCP 工具；上层可以直接连接设备 Server，也可以先经过语义检索代理，只向模型暴露少量稳定入口，再按用户意图召回并执行板端工具。

当前项目的重点是 Linux/C++ 中间件、协议处理、动态插件、设备能力封装和板端部署。MCP 在这里是设备能力的标准化调用接口，语义检索是可选的工具选择优化，项目不包含完整的 LLM Agent 编排循环。

## AI 协作入口（先读）

这份 README 首先是一份**项目长期上下文**，用于让新的 AI 会话快速理解用户为什么做这个项目、已经做了什么、哪些说法有代码和硬件证据、接下来怎样改进。其次才是面向普通访客的构建与使用手册。

AI 接手任务时，应先读本节和“当前状态”，再按具体任务查阅后面的协议、插件、硬件、语义检索和部署细节。不要仅凭旧对话或文件名推断实现。

### 用户目标与约束

- 用户正在准备嵌入式软件、嵌入式 Linux、Linux C++ 相关实习和秋招；
- 主投方向是嵌入式 Linux 应用、Linux C++、边缘计算、IoT 网关和设备管理中间件；
- 当前不把纯 STM32/51、裸机固件、电机控制、BSP 或深度内核驱动作为求职主线；
- 时间有限，项目改进应优先选择能真实跑通、容易复现、面试能讲清楚的内容；
- 项目不能继续包装成“以 AI Agent 为主体”，MCP 和 Embedding 应服务于设备能力接入，而不是遮住 Linux/C++ 主线；
- 简历和面试必须区分已完成、已验证和计划项，不能把用户态 I2C 写成内核驱动，也不能把在线采集写成硬实时系统。

### 一句话定位

> `local_mcp` 是运行在 Orange Pi 5 上的 C++17 设备能力中间件：它通过 MCP/JSON-RPC、动态插件和 stdio/HTTP 传输，将 Linux 系统状态、配置管理、文件诊断和 SHT30 传感器能力统一暴露给 PC 端客户端；可选语义代理负责在多工具场景下先检索再执行。

目标演示闭环是：**PC 端 Codex 或其他 MCP 客户端 → Orange Pi 5 上的 MCP 中间件 → 动态设备插件 → Linux 系统与真实外设**。当前 Server、插件、SHT30 和语义检索链路已经跑通；Docker 镜像和 PC 端 Codex 的正式接入配置仍属于后续工作，不能写成已完成。

面试时应先讲“Linux 板端服务、协议、插件、I2C 和远程设备管理”，最后再讲语义检索优化。不要以“调用大模型”作为项目开场。

### 项目演进

1. **初始版本**：包含 MCP Server、Client、LLM tool calling、Agent 编排和工具语义检索，整体叙事偏 AI 应用。
2. **方向收敛**：删除完整 Agent 编排主线，把 Client 降为调试和下游通信组件，将 MCP Server、传输层和插件系统放到核心位置。
3. **设备化改造**：增加设备状态采集和配置管理工具，使项目从通用 MCP demo 转向嵌入式 Linux 设备中间件。
4. **真实硬件闭环**：在 Orange Pi 5 上通过 `i2c-dev` 接入 SHT30，实现接线、地址探测、命令发送、CRC 校验、温湿度换算、阈值告警和 MCP 远程调用。
5. **工具选择优化**：保留 Embedding 检索，但放在可选代理层；模型侧只看到 `discover_tools`、`execute_tool`、`refresh_tool_index` 三个稳定入口。

### 为什么这样实现

| 选择 | 原因 | 面试时应强调 |
| --- | --- | --- |
| MCP 作为统一接口 | 上层不必了解底层能力来自 `/proc`、文件系统还是 I2C | 协议解析、统一 schema、请求路由和设备能力解耦 |
| stdio + HTTP | stdio 适合桌面客户端和本地调试；HTTP 适合板端常驻和远程访问 | 传输差异被 Server 上层屏蔽，但当前 HTTP 是轻量承载，不夸大标准兼容范围 |
| 动态 `.so` 插件 | 新设备能力可以独立开发、注册和部署，主程序不需要写死全部工具 | `dlopen/dlsym`、C ABI 入口、版本校验、注册表和工具名路由 |
| SHT30 而不是复杂 IMU | 硬件门槛低、成功率高，且贴合设备环境监控，适合秋招前形成真实闭环 | 用户态 I2C、寄存器命令、6 字节帧、CRC8、异常路径 |
| 用户态 `i2c-dev` | 当前重点是 Linux C++ 中间件和工程闭环，开发风险低于临时补写内核驱动 | 主动说明它不是 kernel module；如投驱动岗，需要另做内核驱动项目 |
| 配置临时文件 + `rename` | 避免写入中断后留下半份 JSON | 参数校验和原子替换；当前没有备份回滚 |
| 固定三工具语义代理 | 工具数量增大时减少全量工具上下文和误调用概率 | Embedding、L2 归一化、余弦相似度、Top-K 和缓存失效条件 |
| `src/retrieval` 命名 | 当前只有检索，没有生成，叫 `rag` 或 `agent` 都不准确 | 目录职责与真实实现保持一致 |

### 当前事实基线

- 实际板卡是 **Orange Pi 5（RK3588S）**，不是 Orange Pi 5B；
- 远端 SSH 别名是 `orangepiHome`，项目路径是 `/home/orangepi/Project/mcp_server`；
- SHT30 接在物理引脚 `21=SDA`、`19=SCL`，使用 `i2c3-m0` 和 `/dev/i2c-3`；
- 真实传感器地址为 `0x44`，默认调用已验证，不需要显式传 `device`；
- 当前共有 5 个动态插件、10 个设备工具；
- 当前 Embedding 服务为 SiliconFlow，模型为 `Qwen/Qwen3-Embedding-4B`；
- 完整 CTest、stdio/HTTP smoke test、真实 SHT30 调用和真实语义召回均已通过；
- `semantic_proxy_stdio` 运行后没有交互提示，等待 stdin JSON-RPC 属于正常行为；
- `面试准备.md` 含有历史版本内容和已删除文件引用，只能作为素材，不能高于当前代码、测试和 README。

信息可信度按以下顺序判断：

```text
当前源码和构建结果 > tests/ > 本 README 的当前事实 > 面试准备.md > 历史对话
```

### AI 应如何辅助用户

当用户要求**改进项目**时：

- 先判断改动是否强化 Linux/C++、设备管理、可靠性、部署或可观测性主线；
- 优先完成真实可验证的功能，不为了显得复杂而继续堆 Agent、模型或概念；
- 先检查当前 dirty worktree，保留用户已有改动，不擅自提交、清理或回滚；
- 修改后按风险运行相关构建、CTest；涉及 SHT30、HTTP 或检索时，再跑真实链路；
- 行为、配置、目录或部署方式发生变化时同步 README。

当用户要求**准备面试**时：

- 从实际类、函数、协议请求和错误路径出题，而不是只问概念；
- 回答应包含“为什么这样设计、替代方案是什么、当前不足是什么”；
- 明确哪些是现有实现，哪些只是改进方向；
- 如果面试问题偏 MCU、BSP 或驱动，应指出项目覆盖边界，并帮助用户准备诚实的转接回答。

当用户要求**写简历描述**时：

- 主体顺序建议为：C++17 MCP Server → stdio/HTTP → 动态插件 → Linux 设备工具 → SHT30 → ARM64 部署 → 语义检索优化；
- 可以写“在线监控”“状态采集”“远程查询”，不要轻易写“实时监控”；
- 可以写“用户态 I2C 采集”，不要写“Linux I2C 内核驱动”；
- 可以写“原子配置更新”，不要写“备份回滚”；
- 可以写“可选语义 Top-K 召回”，不要把项目标题写成 AI Agent 平台。

### 功能完成标准

一个新能力只有同时满足以下条件，才适合进入简历和面试主线：

1. 代码已经进入当前仓库并能重新构建；
2. 至少有参数校验、成功路径和主要失败路径；
3. 有自动化测试，或能说明为什么必须用真实硬件测试；
4. 在 Orange Pi 5 上完成真实调用并保留可复现命令；
5. README 已说明用途、调用方式、设计原因和实现边界；
6. 用户能够不看代码讲清调用链、关键类、异常处理和改进方向。

### 后续改进优先级

按当前求职目标，建议 AI 优先推动：

1. **P0：可复现与整洁度**——保持构建、测试、真实硬件演示稳定，清理过时文档和构建产物管理问题；
2. **P1：安全与可靠性**——HTTP 鉴权/TLS、filesystem 和 config 路径白名单、审计日志、调用超时；
3. **P1：部署完整度**——systemd unit、Dockerfile、ARM64 镜像和 PC 端 MCP 接入说明；
4. **P2：工程指标**——补充工具数量扩大后的召回率、延迟、缓存命中和 token 消耗测试；
5. **P2：设备能力**——增加与设备管理主线一致的工具，而不是为了“更底层”随意堆外设；
6. **独立补充项**——如果要投驱动/BSP 岗，另做 GPIO/I2C platform driver 或字符设备项目，不把本项目用户态实现包装成驱动项目。

## 当前状态

| 项目 | 当前实现 |
| --- | --- |
| 语言与标准 | C++17 |
| 目标平台 | Linux / ARM64，已在 Orange Pi 5 验证 |
| MCP 核心方法 | `initialize`、`ping`、`tools/list`、`tools/call` |
| 传输方式 | 换行分隔 JSON 的 stdio；HTTP POST；可选单次 SSE 响应 |
| 插件机制 | `dlopen` / `dlsym` 动态加载 `.so` |
| 内置插件 | filesystem、device_status、device_config、environment_sensor、tool_inventory |
| 内置设备工具 | 10 个 |
| 真实外设 | SHT30，`/dev/i2c-3`，地址 `0x44` |
| 语义检索 | OpenAI 兼容 Embeddings API、内存余弦检索、本地索引缓存 |
| 当前 Embedding | SiliconFlow `Qwen/Qwen3-Embedding-4B`，实测返回 2560 维向量 |
| 测试 | 协议、插件、配置、stdio、HTTP、语义代理 smoke test |

一次真实硬件调用中，Server 在 `/dev/i2c-3` 自动发现 `0x44`，成功读取 SHT30 温湿度数据并通过 CRC 校验；语义检索查询“读取设备环境温度和湿度”时，能够将 `get_environment_status` 和 `get_environment_alert` 排在前两位。

## 架构

```mermaid
flowchart LR
    Client["MCP Client / 上位应用"]
    Proxy["semantic_proxy_stdio\n固定暴露 3 个工具"]
    Embedding["OpenAI-compatible\nEmbeddings API"]
    Server["local_mcp Server\nstdio / HTTP"]
    Registry["PluginRegistry"]
    Loader["DynamicPluginLoader\ndlopen / dlsym"]
    Status["device_status.so"]
    Config["device_config.so"]
    Sensor["environment_sensor.so"]
    Files["filesystem.so"]
    Inventory["tool_inventory.so"]
    Linux["/proc / sysfs / filesystem"]
    I2C["/dev/i2c-3 → SHT30"]

    Client -->|"MCP stdio"| Proxy
    Client -->|"也可直接连接"| Server
    Proxy -->|"构建索引 / 查询向量"| Embedding
    Proxy -->|"下游 stdio 或 HTTP"| Server
    Server --> Registry
    Loader --> Registry
    Registry --> Status
    Registry --> Config
    Registry --> Sensor
    Registry --> Files
    Registry --> Inventory
    Status --> Linux
    Config --> Linux
    Files --> Linux
    Sensor --> I2C
```

系统分为两层：

1. **设备 Server**：解析 MCP/JSON-RPC 请求，扫描动态插件，注册工具并执行调用。
2. **语义代理**：从下游 Server 获取完整工具列表，通过 Embedding 和余弦相似度召回相关工具，再把明确的工具调用转发给设备 Server。

语义代理是可选组件。工具数量较少或客户端本身已经具备可靠的工具选择能力时，可以直接连接 `local_mcp_server_stdio` 或 `local_mcp_server_http`。

## 核心设计

### MCP 协议层

`McpRequestHandler` 负责解析 JSON-RPC 请求并生成 MCP 响应，当前支持：

| 方法 | 作用 |
| --- | --- |
| `initialize` | 返回协议版本、Server 信息和 tools 能力 |
| `server/discover` | 项目兼容入口，当前行为与 `initialize` 相同 |
| `ping` | 存活检查 |
| `tools/list` | 返回工具名称、描述、输入 schema、分类和关键词 |
| `tools/call` | 按工具名路由调用，并返回 MCP `content` 与 `isError` |
| `notifications/*` | 作为通知处理，不返回响应 |

协议版本声明为 `2024-11-05`。非法 JSON、无效参数、未知方法和内部异常会转换为对应的 JSON-RPC error。

### 传输层

| 传输 | 实现 | 适用场景 |
| --- | --- | --- |
| stdio | stdin 每行接收一个 JSON 请求，stdout 每行返回一个 JSON 响应 | 桌面 MCP 客户端、本地子进程、SSH 远程拉起 |
| HTTP | `POST /mcp` 发送 JSON-RPC，请求与响应一一对应 | 板端常驻服务、局域网调用 |
| HTTP + SSE | 当 `Accept` 包含 `text/event-stream` 时，将单次响应包装成一个 `message` 事件 | 兼容需要 SSE 内容类型的调用端 |

这里的 SSE 是单次事件响应，不是持久会话或 token 流式输出；HTTP 层也是项目自定义的轻量 JSON-RPC 承载，不应描述为完整实现了所有 MCP Streamable HTTP 行为。

### 动态插件

Server 默认扫描“可执行文件所在目录下的 `plugins/`”，按文件名排序加载所有 `.so`：

1. `dlopen(..., RTLD_NOW | RTLD_LOCAL)` 加载共享库；
2. `dlsym` 查找统一入口 `local_mcp_get_tool_plugin_api`；
3. 校验插件 API 版本、`plugin_id` 和 create/destroy 函数；
4. 创建 `ToolPlugin` 实例并注册到 `PluginRegistry`；
5. `tools/call` 时按工具名路由到对应插件。

当前动态插件 API 版本为 `1`。插件与主程序共享 C++ `ToolPlugin` 类型，因此应使用兼容的编译器、标准库和构建选项，不建议混用 ABI 不兼容的工具链。

为保证基础诊断能力，当前加载器要求 `filesystem` 插件存在；插件目录为空、插件 ABI 不匹配或缺少 filesystem 插件时，Server 会拒绝启动并返回明确错误。

### 语义检索

`ToolSemanticSelector` 将工具名称、描述、分类和关键词拼成工具文档，调用 OpenAI 兼容的 `/v1/embeddings` 接口生成向量。所有向量经过 L2 归一化，查询时直接用点积计算余弦相似度并返回 Top-K。

工具索引可以写入本地 JSON 缓存。缓存会校验以下内容：

- 缓存版本；
- Embedding base URL；
- 模型名称；
- 工具文档及顺序；
- 向量数量和维度。

任一项变化都会视为 cache miss，并重新请求工具向量。查询向量仍会在每次 `discover_tools` 时调用 Embedding API。

## 目录结构

```text
mcp_server/
├── apps/
│   ├── server_stdio/          # stdio MCP Server 入口
│   ├── server_http/           # HTTP MCP Server 入口
│   ├── proxy_stdio/           # stdio 语义代理入口
│   └── chat_cli/              # 手动调试客户端
├── include/local_mcp/
│   ├── core/                  # 插件接口、动态 ABI、注册中心、运行时接口
│   ├── mcp/                   # MCP 请求处理公共接口
│   ├── client/                # stdio MCP Client 公共接口
│   └── plugins/               # 各插件公共声明
├── src/
│   ├── core/                  # 插件加载、注册和 Server 公共启动逻辑
│   ├── mcp/                   # JSON-RPC / MCP 协议实现
│   ├── client/                # stdio MCP Client 实现
│   ├── retrieval/             # Embedding、缓存和 Top-K 检索
│   ├── proxy/                 # 语义代理和下游 MCP 适配
│   └── plugins/
│       ├── filesystem/        # 目录、文件搜索与文本读取
│       ├── device_status/     # Linux 设备状态采集
│       ├── device_config/     # 配置读取、校验和原子写入
│       ├── environment_sensor/# SHT3x I2C 温湿度采集
│       └── tool_inventory/    # 工具数量和名称盘点
├── config/                    # 示例设备配置
├── cmake/toolchains/          # ARM64 交叉编译工具链示例
├── tests/                     # 单元测试与传输层 smoke test
├── demo/name_mangling_demo/   # extern "C"、ELF 符号和插件 ABI 演示
├── third_party/               # cpp-httplib、nlohmann/json
└── build/                     # CMake 构建产物，不提交 Git
```

## 环境要求

### 软件

- Linux；
- 支持 C++17 的 GCC 或 Clang；
- CMake 3.16 及以上；
- pthread、`dl`；
- OpenSSL 开发库；
- Brotli 开发库；
- SHT30 联调时需要 `i2c-tools`。

Ubuntu / Orange Pi Ubuntu 可以安装：

```bash
sudo apt update
sudo apt install -y \
  build-essential \
  cmake \
  libssl-dev \
  libbrotli-dev \
  i2c-tools
```

`cpp-httplib` 和 `nlohmann/json` 已放在 `third_party/`，不需要额外下载。

### 硬件（温湿度功能）

- Orange Pi 5；
- SHT30/SHT31 I2C 温湿度模块；
- 4 根母对母杜邦线。

不接传感器也可以构建和运行其余工具；调用环境传感器工具时会返回结构化硬件错误。

## 构建与测试

### 默认构建

```bash
cd /home/orangepi/Project/mcp_server
cmake -S . -B build
cmake --build build -j2
ctest --test-dir build --output-on-failure
```

主要产物：

| 产物 | 路径 |
| --- | --- |
| stdio Server | `build/apps/server_stdio/local_mcp_server_stdio` |
| HTTP Server | `build/apps/server_http/local_mcp_server_http` |
| 调试 CLI | `build/apps/chat_cli/local_mcp_chat_cli` |
| 语义代理 | `build/apps/proxy_stdio/semantic_proxy_stdio` |
| stdio 运行时插件 | `build/apps/server_stdio/plugins/*.so` |
| HTTP 运行时插件 | `build/apps/server_http/plugins/*.so` |
| 测试程序 | `build/tests/local_mcp_tests` |

构建 Server 目标时，CMake 会使用 `copy_if_different` 将最新插件同步到对应的运行目录，避免增量构建后 Server 仍加载旧 `.so`。

### 构建选项

| 选项 | 默认值 | 说明 |
| --- | --- | --- |
| `BUILD_STDIO_SERVER` | `ON` | 构建 stdio Server |
| `BUILD_HTTP_SERVER` | `ON` | 构建 HTTP Server |
| `BUILD_DEBUG_CHAT_CLI` | `ON` | 构建调试 CLI |
| `BUILD_SEMANTIC_RETRIEVAL` | `ON` | 构建语义检索库 |
| `BUILD_SEMANTIC_PROXY` | `ON` | 构建语义代理，依赖 retrieval |
| `LOCAL_MCP_ENABLE_TESTS` | `ON` | 构建并注册 CTest |
| `LOCAL_MCP_WARNINGS_AS_ERRORS` | `ON` | 将编译警告视为错误 |
| `LOCAL_MCP_ENABLE_ASAN` | `OFF` | 启用 AddressSanitizer |
| `LOCAL_MCP_ENABLE_UBSAN` | `OFF` | 启用 UndefinedBehaviorSanitizer |

示例：只构建设备 Server，不构建语义检索代理：

```bash
cmake -S . -B build-server \
  -DBUILD_SEMANTIC_RETRIEVAL=OFF \
  -DBUILD_SEMANTIC_PROXY=OFF
cmake --build build-server -j2
```

### 安装到独立目录

```bash
cmake --install build --prefix "$PWD/dist"
```

当前安装布局将可执行文件放入 `dist/bin/`，插件放入 `dist/plugins/`。由于 Server 默认查找“可执行文件旁的 `plugins/`”，使用该安装布局时需要显式指定插件目录：

```bash
./dist/bin/local_mcp_server_stdio \
  --plugins-dir="$PWD/dist/plugins" \
  --config="$PWD/config/device-config.example.json"
```

## 运行设备 Server

### 使用调试 CLI

调试 CLI 会自动拉起相邻构建目录中的 stdio Server：

```bash
./build/apps/chat_cli/local_mcp_chat_cli \
  config=./config/device-config.example.json
```

支持的交互命令：

```text
help
tools
call <tool_name> <json_arguments>
exit
quit
```

示例：

```text
mcp> tools
mcp> call get_device_status {"sections":["cpu","memory","network"]}
mcp> call get_environment_status {}
mcp> call get_environment_alert {"thresholds":{"temperature_max_c":30}}
```

CLI 启动参数使用 `key=value` 形式：

| 参数 | 说明 |
| --- | --- |
| `config=/path/config.json` | 设备配置文件路径 |
| `pluginsDir=/path/plugins` | 自定义插件目录 |
| `testTools=on\|off` | 是否加载测试插件，默认 `off` |

### 直接运行 stdio Server

```bash
./build/apps/server_stdio/local_mcp_server_stdio \
  --config=./config/device-config.example.json
```

stdio Server 没有交互提示，它等待 stdin 中的逐行 JSON-RPC。手动测试：

```bash
printf '%s\n' \
  '{"jsonrpc":"2.0","id":1,"method":"tools/list"}' \
  | ./build/apps/server_stdio/local_mcp_server_stdio \
      --config=./config/device-config.example.json
```

### 运行 HTTP Server

默认监听 `0.0.0.0:3000`：

```bash
./build/apps/server_http/local_mcp_server_http \
  --config=./config/device-config.example.json
```

可通过环境变量修改监听地址：

```bash
MCP_HTTP_HOST=127.0.0.1 \
MCP_HTTP_PORT=3100 \
./build/apps/server_http/local_mcp_server_http \
  --config=./config/device-config.example.json
```

HTTP 路由：

| 路由 | 行为 |
| --- | --- |
| `GET /` | 返回运行说明 |
| `GET /healthz` | 返回 `{"status":"ok"}` |
| `POST /mcp` | 处理 MCP/JSON-RPC 请求 |
| `GET /mcp` | 返回 405 |

健康检查：

```bash
curl -s http://127.0.0.1:3000/healthz
```

列出工具：

```bash
curl -s http://127.0.0.1:3000/mcp \
  -H 'Content-Type: application/json' \
  -d '{"jsonrpc":"2.0","id":1,"method":"tools/list"}'
```

调用设备状态工具：

```bash
curl -s http://127.0.0.1:3000/mcp \
  -H 'Content-Type: application/json' \
  -d '{
    "jsonrpc":"2.0",
    "id":2,
    "method":"tools/call",
    "params":{
      "name":"get_device_status",
      "arguments":{"sections":["cpu","memory"]}
    }
  }'
```

请求单次 SSE 响应：

```bash
curl -sN http://127.0.0.1:3000/mcp \
  -H 'Content-Type: application/json' \
  -H 'Accept: text/event-stream' \
  -d '{"jsonrpc":"2.0","id":3,"method":"ping"}'
```

### Server 通用参数

| 参数 | 说明 |
| --- | --- |
| `--config=/path/config.json` | 设置 device_config 插件读写的配置文件；默认 `/etc/local_mcp/config.json` |
| `--plugins-dir=/path/plugins` | 覆盖默认插件扫描目录 |
| `--log-level=debug\|info\|warn\|error` | 设置日志级别环境，默认 `info` |
| `--add-test-tools=on\|off` | 是否加载标记为测试用途的插件 |
| `--dump-tools-json` | 输出工具数量、名称、描述、分类和关键词后退出 |
| `--version` | 输出程序版本后退出 |

## 内置工具

当前五个动态插件共提供 10 个工具。

### filesystem

| 工具 | 作用 | 主要参数 |
| --- | --- | --- |
| `list_directory` | 列出目录的直接子项 | `path` 必填；`entry_type=any/file/directory`；`max_entries` 默认 50、上限 200 |
| `find_files` | 按名称递归搜索文件或目录 | `name` 必填；`start_path` 默认 `$HOME`；`match_mode=exact/contains`；`max_results` 默认 20、上限 50 |
| `read_file` | 按行读取文本文件 | `path` 必填；`start_line` 默认 1；`max_lines` 默认 200、上限 500 |

`read_file` 会拒绝普通目录和检测到空字节的二进制文件；递归搜索跳过无权限条目和符号链接。当前没有路径白名单，实际访问范围由 Server 进程的 Linux 用户权限决定。

### device_status

| 工具 | 作用 | 主要参数 |
| --- | --- | --- |
| `get_device_status` | 采集板端运行状态 | 可选 `sections`：`cpu`、`memory`、`disk`、`network`、`process`、`version` |

未传 `sections` 时返回全部分类。数据主要来自 Linux `/proc`、文件系统和系统调用，适合在线巡检，不应描述为硬实时监控。

### device_config

| 工具 | 作用 | 主要参数 |
| --- | --- | --- |
| `get_device_config` | 读取当前配置路径、存在状态和 JSON 内容 | 无 |
| `validate_device_config` | 校验候选配置，不写文件 | `config` 必填且必须为 object |
| `apply_device_config` | 校验通过后原子替换配置文件 | `config` 必填且必须为 object |

支持校验的字段：

| 字段 | 约束 |
| --- | --- |
| `device_id` | 非空字符串 |
| `report_interval_sec` | 1～86400 的整数 |
| `log_level` | `debug`、`info`、`warn`、`error` |
| `network.hostname` | 字符串 |
| `network.port` | 1～65535 的整数 |
| `features.*` | 布尔值 |

所有字段均为可选；根节点必须是 JSON object。写入时先生成 `<config>.tmp`，成功关闭文件后通过 `rename` 原子替换目标。当前实现没有历史备份和回滚功能。

示例：

```text
call validate_device_config {"config":{"device_id":"orangepi-01","report_interval_sec":30,"log_level":"info"}}
```

### environment_sensor

| 工具 | 作用 | 主要参数 |
| --- | --- | --- |
| `get_environment_status` | 读取 SHT30/SHT31 温湿度 | `device` 默认 `/dev/i2c-3`；`address` 可选，缺省自动探测 `0x44/0x45` |
| `get_environment_alert` | 读取温湿度并按阈值生成告警 | 支持上述参数及 `thresholds` |

默认告警阈值：

| 指标 | 下限 | 上限 |
| --- | ---: | ---: |
| 温度 | 18°C | 28°C |
| 相对湿度 | 30% | 70% |

`thresholds` 可以覆盖 `temperature_min_c`、`temperature_max_c`、`humidity_min_pct`、`humidity_max_pct`。告警代码包括 `TEMPERATURE_LOW`、`TEMPERATURE_HIGH`、`HUMIDITY_LOW`、`HUMIDITY_HIGH`。

### tool_inventory

| 工具 | 作用 | 主要参数 |
| --- | --- | --- |
| `get_tool_inventory` | 返回 Server 当前加载的工具数量，可选返回名称 | `include_names` 默认 false；`limit` 默认 50、上限 500 |

工具盘点通过派生 helper 子进程运行当前 Server 的 `--dump-tools-json` 模式得到结果。

## SHT30 接线与联调

### Orange Pi 5 26-pin 接线

当前项目使用 `i2c3-m0`：

| SHT30 | Orange Pi 5 物理引脚 | 说明 |
| --- | ---: | --- |
| VCC | 1 | 3.3V |
| GND | 6 | GND |
| SDA | 21 | i2c3-m0 SDA |
| SCL | 19 | i2c3-m0 SCL |

建议使用 3.3V 供电。部分模块会将 SDA/SCL 上拉到 VCC，不要让 Orange Pi GPIO 承受 5V I2C 电平。

### 启用 I2C

在 Orange Pi Ubuntu 中确认 `/boot/orangepiEnv.txt` 包含：

```text
overlays=i2c3-m0
```

如果已有其他 overlay，用空格分隔。修改后重启：

```bash
sudo reboot
```

确认设备节点和地址：

```bash
ls -l /dev/i2c-3
sudo i2cdetect -y -r 3
```

正常情况下应看到 `0x44` 或 `0x45`。确保运行 Server 的用户对 `/dev/i2c-3` 有读写权限。

### 调用示例

```text
call get_environment_status {}
```

成功响应中的工具文本类似：

```json
{
  "ok": true,
  "timestamp": "2026-07-10T14:47:19Z",
  "sensor": {
    "type": "SHT30/SHT31-compatible",
    "bus_device": "/dev/i2c-3",
    "address": "0x44",
    "address_probed": true,
    "measurement_command": "0x2400"
  },
  "measurement": {
    "temperature_c": 27.61,
    "humidity_pct": 52.29,
    "raw_frame_hex": "6a 37 68 85 df ff",
    "crc_valid": true
  }
}
```

指定地址或总线：

```text
call get_environment_status {"device":"/dev/i2c-3","address":"0x44"}
```

测试告警：

```text
call get_environment_alert {"thresholds":{"temperature_max_c":27.0}}
```

硬件错误会返回结构化信息，包括错误码、失败步骤、errno 和上下文：

| 错误码 | 含义 |
| --- | --- |
| `I2C_DEVICE_NOT_FOUND` | 无法打开 `/dev/i2c-*` |
| `I2C_TRANSFER_FAILED` | 选择 I2C 从设备失败 |
| `SENSOR_NO_RESPONSE` | 命令写入或 6 字节读取失败，或自动探测无响应 |
| `CRC_MISMATCH` | 温度或湿度数据 CRC 校验失败 |
| `DATA_OUT_OF_RANGE` | 换算结果超出 SHT3x 合理范围 |

## 语义检索代理

### 为什么增加代理层

直接向模型暴露所有设备工具简单直观，但工具数量增加后会带来更长的工具上下文，也会增加模型选错工具的机会。`semantic_proxy_stdio` 对上固定暴露三个控制工具：

| 工具 | 作用 | 主要参数 |
| --- | --- | --- |
| `discover_tools` | 根据自然语言查询返回相关下游工具、相似度、分类和关键词 | `query` 必填；`top_k` 可选；`category` 可选且按分类精确过滤 |
| `execute_tool` | 使用准确工具名和 JSON 参数执行下游工具 | `name` 必填；`arguments` 可选且必须为 object |
| `refresh_tool_index` | 重新拉取下游工具列表并使当前索引失效 | 无 |

典型流程：

```text
用户问题
  → discover_tools(query, top_k)
  → 选择结果中的准确工具名
  → execute_tool(name, arguments)
  → 下游设备 Server 执行真实插件
```

`refresh_tool_index` 重新读取工具列表；新的 Embedding 索引会在下一次 `discover_tools` 时按需从缓存加载或重新构建。

### 配置 SiliconFlow

代理默认读取项目当前目录的 `.env.local`，该文件已被仓库的 `.gitignore` 排除。示例：

```dotenv
LOCAL_MCP_PROXY_DOWNSTREAM_TRANSPORT=stdio
LOCAL_MCP_PROXY_DOWNSTREAM_STDIO_PATH=/home/orangepi/Project/mcp_server/build/apps/server_stdio/local_mcp_server_stdio

LOCAL_MCP_PROXY_EMBEDDING_BASE_URL=https://api.siliconflow.cn
LOCAL_MCP_PROXY_EMBEDDING_API_KEY=your-siliconflow-api-key
LOCAL_MCP_PROXY_EMBEDDING_MODEL=Qwen/Qwen3-Embedding-4B
LOCAL_MCP_PROXY_EMBEDDING_CACHE=/home/orangepi/Project/mcp_server/build/semantic-tool-index.json

LOCAL_MCP_PROXY_TOP_K_DEFAULT=5
```

程序会根据 base URL 自动请求：

- base URL 以 `/v1` 结尾：请求 `/embeddings`；
- 其他情况：请求 `/v1/embeddings`。

配置优先级为：命令行参数 > 当前进程环境变量 > env 文件 > 程序默认值。可以用 `LOCAL_MCP_PROXY_ENV_FILE` 或 `--env-file` 指定其他配置文件。

兼容的旧环境变量：

- `LOCAL_MCP_LLM_BASE_URL`；
- `LOCAL_MCP_LLM_API_KEY`；
- `LOCAL_MCP_LLM_EMBEDDING_MODEL`；
- `LOCAL_MCP_LLM_MODEL`。

### 启动代理

在项目根目录执行：

```bash
./build/apps/proxy_stdio/semantic_proxy_stdio
```

程序启动后不会显示交互提示，而是持续等待 stdin 中的 MCP JSON-RPC；看起来停在终端是正常现象。

手动验证工具列表：

```bash
printf '%s\n' \
  '{"jsonrpc":"2.0","id":1,"method":"tools/list"}' \
  | ./build/apps/proxy_stdio/semantic_proxy_stdio
```

手动验证语义召回：

```bash
printf '%s\n' \
  '{"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"discover_tools","arguments":{"query":"读取设备环境温度和湿度","top_k":3}}}' \
  | ./build/apps/proxy_stdio/semantic_proxy_stdio
```

当前真实测试中，返回结果前两项为：

```text
get_environment_status  score ≈ 0.829
get_environment_alert   score ≈ 0.796
```

调用真实工具：

```bash
printf '%s\n' \
  '{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"execute_tool","arguments":{"name":"get_environment_status","arguments":{}}}}' \
  | ./build/apps/proxy_stdio/semantic_proxy_stdio
```

### 代理命令行参数

| 参数 | 说明 |
| --- | --- |
| `--env-file=/path/.env` | env 文件路径 |
| `--downstream-transport=stdio\|http` | 下游 MCP 传输 |
| `--downstream-stdio-path=/path/server` | stdio Server 路径 |
| `--downstream-http-url=http://host:port/mcp` | HTTP 下游地址 |
| `--embedding-base-url=https://...` | Embedding 服务基础地址 |
| `--embedding-api-key=...` | Embedding API Key |
| `--embedding-model=...` | Embedding 模型名 |
| `--embedding-cache=/path/cache.json` | 工具向量缓存路径 |
| `--top-k-default=N` | 默认召回数量，默认 5 |
| `--version` | 输出代理版本 |

使用 HTTP Server 作为下游：

```dotenv
LOCAL_MCP_PROXY_DOWNSTREAM_TRANSPORT=http
LOCAL_MCP_PROXY_DOWNSTREAM_HTTP_URL=http://127.0.0.1:3000/mcp
```

HTTP 下游需要先单独启动 `local_mcp_server_http`。

## 部署

### 板端原生运行

当前最稳妥的方式是在 Orange Pi 上直接构建并运行。构建目录已经包含正确的插件相邻布局，不需要额外复制 `.so`。

如果要常驻运行 HTTP Server，可以创建 systemd 服务，例如：

```ini
[Unit]
Description=local_mcp device server
After=network.target

[Service]
Type=simple
User=orangepi
WorkingDirectory=/home/orangepi/Project/mcp_server
Environment=MCP_HTTP_HOST=0.0.0.0
Environment=MCP_HTTP_PORT=3000
ExecStart=/home/orangepi/Project/mcp_server/build/apps/server_http/local_mcp_server_http --config=/home/orangepi/Project/mcp_server/config/device-config.example.json
Restart=on-failure
RestartSec=3

[Install]
WantedBy=multi-user.target
```

服务用户需要具备读取系统状态、访问目标文件和读写 `/dev/i2c-3` 的权限。

### ARM64 交叉编译

仓库提供最小 toolchain：

```bash
cmake -S . -B build-aarch64 \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/aarch64-linux-gnu.cmake
cmake --build build-aarch64 -j2
```

主机需要安装 `aarch64-linux-gnu-g++`，并准备 ARM64 版本的 OpenSSL、Brotli 头文件与库。当前 toolchain 只声明编译器和目标架构，不负责自动准备 sysroot。

### 容器部署

当前仓库没有内置 Dockerfile。自行制作镜像时，访问 SHT30 需要向容器透传设备节点：

```bash
docker run --rm \
  --device /dev/i2c-3:/dev/i2c-3 \
  -p 3000:3000 \
  your-local-mcp-image
```

优先使用精确的 `--device`，不建议为方便而长期使用 `--privileged`。

## 测试范围

`local_mcp_tests` 当前覆盖：

- Server 参数解析；
- MCP initialize、工具列表和工具调用路由；
- device_config 读取、校验和写入；
- device_status 结构化采集；
- environment_sensor mock 帧、CRC、换算和告警；
- Embedding 缺少配置时的错误处理；
- 语义代理协议与工具转发；
- env 文件和旧变量兼容；
- stdio Server smoke test；
- HTTP Server smoke test；
- 语义代理 + stdio 下游 smoke test；
- 语义代理 + HTTP 下游 smoke test。

默认测试使用模拟 SHT3x 数据，不依赖真实传感器；真实硬件结果需要单独通过 CLI 或 MCP 调用验证。

启用 Sanitizer：

```bash
cmake -S . -B build-asan \
  -DLOCAL_MCP_ENABLE_ASAN=ON \
  -DLOCAL_MCP_ENABLE_UBSAN=ON
cmake --build build-asan -j2
ctest --test-dir build-asan --output-on-failure
```

## 新增插件

新增设备能力时建议按现有插件结构实现：

1. 在 `include/local_mcp/plugins/<plugin>/` 声明插件类；
2. 在 `src/plugins/<plugin>/` 实现 `ListTools()` 和 `CallTool()`；
3. 编写 `DynamicPluginEntry.cpp`，导出 `extern "C" local_mcp_get_tool_plugin_api()`；
4. 在插件 `CMakeLists.txt` 中使用 `add_library(... MODULE ...)`，移除默认 `lib` 前缀；
5. 在 `src/CMakeLists.txt` 中加入插件子目录；
6. 在 stdio、HTTP Server 的 `local_mcp_enable_dynamic_plugin_runtime` 列表中加入插件 target；
7. 为参数校验、成功结果和失败路径补充测试；
8. 重新构建 Server，确认运行目录内 `.so` 已同步并执行 `--dump-tools-json`。

最小接口：

```cpp
class ToolPlugin {
public:
    virtual ~ToolPlugin() = default;
    virtual std::vector<ToolDefinition> ListTools() const = 0;
    virtual bool CallTool(const std::string& name,
                          const nlohmann::json& arguments,
                          ToolCallResult& result) const = 0;
};
```

每个工具应提供稳定且唯一的名称、清晰描述、JSON Schema、分类和关键词。语义检索会使用这些文本生成工具向量，因此描述质量会直接影响召回结果。

## 面试叙事与问题地图

### 30 秒项目介绍

> 我用 C++17 在 Orange Pi 5 上实现了一个嵌入式 Linux 设备能力中间件。下层实现 MCP/JSON-RPC Server，支持 stdio 和 HTTP 两种访问方式，并通过 `dlopen/dlsym` 动态加载设备插件；目前把 Linux 状态采集、配置管理、文件诊断和 SHT30 温湿度采集封装成 10 个工具。上层还有一个可选语义代理，通过 Embedding Top-K 召回相关工具，避免工具数量增加后把全量描述都交给模型。项目已经在 ARM64 板卡、真实 I2C 传感器和远程调用链路上跑通。

### 讲解顺序

面试展开时建议按下面顺序，不要从大模型开始：

```text
问题背景：上层如何统一访问不同板端能力
  → MCP/JSON-RPC 协议和两种传输
  → 动态插件发现、ABI 校验和工具路由
  → Linux 状态、配置和文件工具
  → SHT30 用户态 I2C 真实链路
  → ARM64 构建部署和测试
  → 多工具场景下的语义检索优化
  → 当前安全边界和后续改进
```

### 高频问题与代码落点

| 面试问题 | 回答重点 | 主要代码 |
| --- | --- | --- |
| 为什么用 MCP，不直接写几个接口？ | 统一工具描述、JSON Schema、发现和调用方式；底层能力与上层客户端解耦 | `src/mcp/McpRequestHandler.cpp` |
| stdio 和 HTTP 如何共用业务逻辑？ | 两个入口只负责收发，请求统一交给 `McpRequestHandler`，插件注册由 `ServerRuntime` 复用 | `apps/server_*`、`src/core/ServerRuntime.cpp` |
| HTTP+SSE 是真正的流式协议吗？ | 当前仅把单次 JSON 响应包装成 SSE message，不是持久连接，主动说明边界 | `apps/server_http/main.cpp` |
| 动态插件怎么加载？ | 扫描 `.so`、`dlopen`、`dlsym`、`extern "C"`、API 版本校验、create/destroy | `src/core/DynamicToolPluginLoader.cpp` |
| 为什么导出函数要 `extern "C"`？ | 避免 C++ name mangling，让 `dlsym` 可以按稳定符号名查找 | `DynamicPluginEntry.cpp`、`demo/name_mangling_demo` |
| 工具名冲突怎么办？ | 注册阶段建立工具到插件的映射，重复或无效定义应在启动阶段失败 | `src/core/PluginRegistry.cpp` |
| 配置更新怎样避免半写？ | 先校验，写入 `.tmp`，关闭成功后 `rename` 原子替换；当前无历史回滚 | `DeviceConfigPlugin.cpp` |
| SHT30 一次读取链路是什么？ | open `/dev/i2c-3`、`ioctl(I2C_SLAVE)`、写 `0x2400`、等待、读 6 字节、CRC、换算 | `EnvironmentSensorPlugin.cpp` |
| 为什么不用内核驱动？ | 求职主线是 Linux C++ 应用和中间件；`i2c-dev` 能低风险完成真实硬件闭环，但不冒充驱动经验 | `EnvironmentSensorPlugin.cpp` |
| 语义检索如何工作？ | 工具文本向量化、L2 归一化、点积得到余弦相似度、Top-K、缓存校验 | `src/retrieval/ToolSemanticSelector.cpp` |
| 缓存什么时候失效？ | 版本、base URL、模型、工具文本、数量或维度变化时失效 | `TryLoadEmbeddingCache` |
| 项目最需要改进什么？ | HTTP 安全、路径白名单、插件超时隔离、部署产物、量化 benchmark | “安全边界与当前限制” |

### AI 生成面试题时的要求

AI 可以按三层难度帮助用户练习：

- **基础层**：项目结构、请求流程、工具作用、构建和调用；
- **实现层**：类之间的关系、系统调用、JSON 校验、动态链接、I2C 帧和检索算法；
- **追问层**：异常场景、线程安全、ABI 兼容、HTTP 安全、性能瓶颈、替代方案和取舍。

每个回答最好包含四部分：**结论 → 当前实现 → 为什么这样做 → 如果继续改进会怎么做**。如果代码没有实现某项能力，应直接说“当前没有”，再给合理方案，不能用未来计划冒充现状。

## 安全边界与当前限制

这个项目目前适合可信本机或受控局域网内的开发、演示和设备管理实验。正式部署前需要注意：

- HTTP Server 当前没有鉴权、访问控制和传输层 TLS；
- filesystem 插件没有路径白名单，权限边界等同于 Server 进程用户；
- `apply_device_config` 可以改写通过 `--config` 指定的文件；
- 动态插件运行在 Server 进程内，没有进程级故障隔离和执行超时；
- HTTP+SSE 是单次响应封装，不是完整的持久流式会话；
- SHT30 通过用户态 `i2c-dev` 访问，不是 Linux 内核 I2C 驱动；
- device_status 是在线状态采集，不提供硬实时延迟保证；
- 当前没有内置 Dockerfile、systemd unit、限流和审计日志。

面向实际设备部署，建议优先补充 HTTP 鉴权/TLS、文件与配置路径白名单、操作审计、插件超时与隔离，以及最小权限运行用户。

## 常见问题

### Server 报 `No dynamic plugins were found`

确认插件目录存在并包含 `.so`：

```bash
find ./build/apps/server_stdio/plugins -maxdepth 1 -name '*.so' -ls
```

如果手动移动过可执行文件，使用 `--plugins-dir` 指定实际目录。增量修改插件后应重新构建对应 Server target，而不只是单独构建插件。

### Server 报缺少 filesystem 插件

加载器将 filesystem 视为基础插件。确认 `filesystem.so` 存在、ABI 版本一致，并能被 `dlopen` 正常解析依赖。

### 运行语义代理后终端没有输出

这是正常行为。它是 stdio MCP Server，不是聊天 CLI，会等待逐行 JSON-RPC。使用 MCP 客户端连接，或使用本文的 `printf` 示例调试。

### `discover_tools` 提示缺少模型配置

至少需要配置：

```text
LOCAL_MCP_PROXY_EMBEDDING_BASE_URL
LOCAL_MCP_PROXY_EMBEDDING_MODEL
```

远程服务通常还需要 `LOCAL_MCP_PROXY_EMBEDDING_API_KEY`。确认从项目根目录启动，或者显式传入 `--env-file`。

### Embedding 请求失败

检查网络、base URL、模型名、API Key 和系统 CA 证书。项目通过 OpenSSL 启用 cpp-httplib HTTPS，并默认校验服务端证书。

### 找不到 `/dev/i2c-3`

确认 `i2c3-m0` overlay 已启用并完成重启：

```bash
grep overlays /boot/orangepiEnv.txt
ls -l /dev/i2c-3
```

### `/dev/i2c-3` 存在但探测不到 `0x44`

依次检查：

1. SDA 是否连接物理 21；
2. SCL 是否连接物理 19；
3. VCC/GND 是否正确；
4. 模块地址是否为 `0x45`；
5. Server 用户是否有 I2C 权限；
6. 使用 `sudo i2cdetect -y -r 3` 复查。

### 修改默认总线后仍访问旧路径

通常是运行目录中残留旧版插件。重新构建对应 Server，并比较源码插件与运行时插件哈希：

```bash
cmake --build build --target local_mcp_server_stdio -j2
sha256sum \
  build/src/plugins/environment_sensor/environment_sensor.so \
  build/apps/server_stdio/plugins/environment_sensor.so
```

## 后续方向

- 为 HTTP Server 增加认证、TLS、限流和审计；
- 为 filesystem 和 device_config 增加路径白名单；
- 增加插件调用超时、异常隔离和热更新策略；
- 增加 systemd、Docker 和 ARM64 发布产物；
- 增加设备指标历史记录、阈值策略和告警输出；
- 接入更多真实外设或 Linux 子系统；
- 补充工具规模扩大后的召回准确率、延迟和 token 消耗基准。

## 相关资料

- [SiliconFlow Embeddings API](https://api-docs.siliconflow.cn/docs/api/embeddings-post)
- [Linux I2C userspace interface](https://docs.kernel.org/i2c/dev-interface.html)
- [cpp-httplib](https://github.com/yhirose/cpp-httplib)
- [nlohmann/json](https://github.com/nlohmann/json)
