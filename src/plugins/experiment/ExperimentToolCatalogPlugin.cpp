// 实验工具目录插件实现。
// 该文件负责生成一批语义可区分、可被 MCP 调用的 mock tools，
// 用于放大把全部工具发给大模型时的 token 成本，支撑检索选工具实验。
#include "local_mcp/plugins/experiment/ExperimentToolCatalogPlugin.h"

#include <algorithm>
#include <array>
#include <sstream>
#include <string>
#include <utility>

using json = nlohmann::json;

namespace local_mcp::plugins::experiment {
namespace {

struct DomainSpec {
    const char* key;
    const char* resource_label;
    const char* business_context;
    const char* team_label;
};

struct ActionSpec {
    const char* key;
    const char* verb_phrase;
    const char* outcome_phrase;
};

constexpr std::array<DomainSpec, 10> kDomains = {{
    {"ticket", "工单", "客户问题和内部协同事项", "服务台"},
    {"deployment", "部署任务", "应用发布和环境变更流程", "发布工程"},
    {"alert", "告警规则", "监控阈值和通知升级策略", "可观测性"},
    {"calendar", "日程安排", "会议协同和排班计划", "行政运营"},
    {"document", "知识文档", "内部知识库和标准操作手册", "知识管理"},
    {"crm", "客户记录", "销售线索和客户生命周期管理", "客户成功"},
    {"report", "报表任务", "经营分析和周期性数据汇总", "商业分析"},
    {"approval", "审批流程", "预算、采购和权限审批链路", "流程治理"},
    {"inventory", "库存记录", "资产台账和仓储流转操作", "供应链"},
    {"onboarding", "入职流程", "员工入离职和设备开通流程", "人力资源"}
}};

constexpr std::array<ActionSpec, 10> kActions = {{
    {"create", "创建新的", "生成待处理记录并附带上下文"},
    {"update", "更新已有", "修改关键信息并保留变更说明"},
    {"assign", "分派对应的", "指定负责人并记录交接原因"},
    {"escalate", "升级处理中的", "提升优先级并通知下一级团队"},
    {"schedule", "安排执行", "确认时间窗口和执行前置条件"},
    {"summarize", "汇总相关", "整理状态摘要供管理层查看"},
    {"approve", "审批待确认的", "完成审核意见并形成结论"},
    {"export", "导出目标", "生成可下载的归档或分析文件"},
    {"audit", "审计指定", "检查流程轨迹和关键操作记录"},
    {"close", "关闭完成的", "补齐收尾说明并沉淀结果"}
}};

// 构造实验工具的输入 schema，保证每个工具都带有中等长度参数说明。
json BuildInputSchema(const DomainSpec& domain,
                      const ActionSpec& action) {
    return {
        {"type", "object"},
        {"properties", {
            {"resource_ref", {
                {"type", "string"},
                {"description",
                 std::string("要操作的") + domain.resource_label +
                     "唯一标识、名称或搜索关键字，用于定位具体记录。"}
            }},
            {"business_context", {
                {"type", "string"},
                {"description",
                 std::string("描述本次需要") + action.verb_phrase +
                     domain.resource_label +
                     "的业务背景、影响范围和期望结果。"}
            }},
            {"requested_by", {
                {"type", "string"},
                {"description",
                 std::string("发起该") + domain.resource_label +
                     "操作的团队或角色，便于后续回溯和协同。"}
            }},
            {"urgency", {
                {"type", "string"},
                {"description",
                 std::string("本次") + domain.resource_label +
                     "处理的紧急程度，可选 low、medium、high。"}
            }}
        }},
        {"required", json::array({"resource_ref", "business_context"})}
    };
}

// 构造实验工具定义，确保名称、描述和 schema 都具备可检索性。
ToolDefinition BuildToolDefinition(int index) {
    const size_t template_index = static_cast<size_t>(index) %
        (kDomains.size() * kActions.size());
    const size_t domain_index = template_index / kActions.size();
    const size_t action_index = template_index % kActions.size();
    const size_t variant_index = static_cast<size_t>(index) /
        (kDomains.size() * kActions.size());

    const DomainSpec& domain = kDomains[domain_index];
    const ActionSpec& action = kActions[action_index];

    ToolDefinition tool;
    tool.name = std::string(domain.key) + "_" + action.key;
    if (variant_index > 0U) {
        tool.name += "_variant_" + std::to_string(variant_index + 1U);
    }

    std::ostringstream description;
    description << action.verb_phrase << domain.resource_label
                << "，面向" << domain.business_context
                << "场景，由" << domain.team_label
                << "团队使用，用来" << action.outcome_phrase << "。";
    if (variant_index > 0U) {
        description << " 该变体用于模拟同一业务域下不同地区或业务单元的专属流程。";
    }

    tool.description = description.str();
    tool.input_schema = BuildInputSchema(domain, action);
    return tool;
}

}  // namespace

// 按给定数量生成实验工具定义，并缓存工具名集合供快速分发。
ExperimentToolCatalogPlugin::ExperimentToolCatalogPlugin(int tool_count) {
    const int normalized_count = std::max(tool_count, 1);
    tools_.reserve(static_cast<size_t>(normalized_count));
    for (int i = 0; i < normalized_count; ++i) {
        ToolDefinition tool = BuildToolDefinition(i);
        tool_names_.insert(tool.name);
        tools_.push_back(std::move(tool));
    }
}

// 返回实验模式下暴露给 MCP 的 mock 工具全集。
std::vector<ToolDefinition> ExperimentToolCatalogPlugin::ListTools() const {
    return tools_;
}

// 执行一个实验工具的 stub 调用，并返回固定成功文本，避免链路中断。
bool ExperimentToolCatalogPlugin::CallTool(const std::string& name,
                                           const nlohmann::json& arguments,
                                           ToolCallResult& result) const {
    if (tool_names_.count(name) == 0U) {
        return false;
    }

    std::ostringstream oss;
    oss << "Experiment tool '" << name << "' executed successfully.\n"
        << "Arguments: " << arguments.dump();
    result.is_error = false;
    result.text = oss.str();
    return true;
}

}  // namespace local_mcp::plugins::experiment
