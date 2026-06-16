// 计算器插件实现。
// 该文件负责暴露一个 calculate 工具，支持加减乘除四则运算，
// 供大模型在需要确定数值结果时直接调用。
#include "local_mcp/plugins/calculator/CalculatorPlugin.h"

#include <cmath>
#include <limits>
#include <sstream>
#include <string>

using json = nlohmann::json;

namespace local_mcp::plugins::calculator {
namespace {

// 构造对象类型 schema，复用于计算器工具的参数定义。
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

// 统一解析数值参数，接受整数和浮点数。
bool ParseNumberArgument(const json& arguments,
                         const char* key,
                         double& value,
                         ToolCallResult& result) {
    if (!arguments.contains(key) || !arguments[key].is_number()) {
        result.is_error = true;
        result.text = std::string("参数错误: ") + key + " 必须是数字。";
        return false;
    }
    value = arguments[key].get<double>();
    return true;
}

// 统一解析 operation 参数，并限制为当前支持的四则运算。
bool ParseOperation(const json& arguments,
                    std::string& operation,
                    ToolCallResult& result) {
    if (!arguments.contains("operation") || !arguments["operation"].is_string()) {
        result.is_error = true;
        result.text = "参数错误: operation 必须是字符串。";
        return false;
    }

    operation = arguments["operation"].get<std::string>();
    if (operation != "add" &&
        operation != "subtract" &&
        operation != "multiply" &&
        operation != "divide") {
        result.is_error = true;
        result.text = "参数错误: operation 只能是 add、subtract、multiply 或 divide。";
        return false;
    }
    return true;
}

// 格式化 double 结果，尽量避免多余的小数尾巴。
std::string FormatNumber(double value) {
    if (std::fabs(value) < std::numeric_limits<double>::epsilon()) {
        value = 0.0;
    }

    std::ostringstream oss;
    oss.precision(15);
    oss << value;
    return oss.str();
}

// 执行四则运算并返回可读文本。
ToolCallResult RunCalculate(const json& arguments) {
    ToolCallResult result;
    std::string operation;
    double left = 0.0;
    double right = 0.0;
    if (!ParseOperation(arguments, operation, result) ||
        !ParseNumberArgument(arguments, "left", left, result) ||
        !ParseNumberArgument(arguments, "right", right, result)) {
        return result;
    }

    double computed = 0.0;
    const char* symbol = "?";
    if (operation == "add") {
        computed = left + right;
        symbol = "+";
    } else if (operation == "subtract") {
        computed = left - right;
        symbol = "-";
    } else if (operation == "multiply") {
        computed = left * right;
        symbol = "*";
    } else {
        if (std::fabs(right) < std::numeric_limits<double>::epsilon()) {
            result.is_error = true;
            result.text = "计算失败: 除数不能为 0。";
            return result;
        }
        computed = left / right;
        symbol = "/";
    }

    result.text =
        FormatNumber(left) + " " + symbol + " " + FormatNumber(right) +
        " = " + FormatNumber(computed);
    return result;
}

}  // namespace

// 返回计算器插件对外暴露的全部工具定义。
std::vector<ToolDefinition> CalculatorPlugin::ListTools() const {
    return {
        {
            "calculate",
            "执行加减乘除四则运算，适合需要精确数值结果的场景。",
            BuildObjectSchema(
                {
                    {"operation", {
                        {"type", "string"},
                        {"description", "运算类型，可选 add、subtract、multiply、divide"}
                    }},
                    {"left", {
                        {"type", "number"},
                        {"description", "左操作数"}
                    }},
                    {"right", {
                        {"type", "number"},
                        {"description", "右操作数"}
                    }}
                },
                json::array({"operation", "left", "right"}))
        }
    };
}

// 按工具名分发到具体计算逻辑。
bool CalculatorPlugin::CallTool(const std::string& name,
                                const nlohmann::json& arguments,
                                ToolCallResult& result) const {
    if (name == "calculate") {
        result = RunCalculate(arguments);
        return true;
    }
    return false;
}

}  // namespace local_mcp::plugins::calculator
