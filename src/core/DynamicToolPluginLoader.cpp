// 动态 tools 插件加载器实现。
// 该文件负责扫描 plugins 目录、通过 dlopen/dlsym 加载 .so 插件，
// 并把创建出的 ToolPlugin 包装后注册进 PluginRegistry。
#include "local_mcp/core/DynamicToolPluginLoader.h"

#include <algorithm>
#include <limits.h>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <dlfcn.h>
#include <unistd.h>

#include "local_mcp/core/DynamicToolPluginApi.h"

namespace fs = std::filesystem;

namespace local_mcp {
namespace {

using GetDynamicToolPluginApiFn = const DynamicToolPluginApi* (*)();

// 包装动态加载的 ToolPlugin 实例，负责在析构时销毁插件对象并关闭共享库句柄。
class DynamicToolPluginAdapter : public ToolPlugin {
public:
    DynamicToolPluginAdapter(void* library_handle,
                             std::string plugin_id,
                             ToolPlugin* plugin,
                             void (*destroy_plugin)(ToolPlugin*))
        : library_handle_(library_handle),
          plugin_id_(std::move(plugin_id)),
          plugin_(plugin),
          destroy_plugin_(destroy_plugin) {}

    ~DynamicToolPluginAdapter() override {
        if (plugin_ != nullptr && destroy_plugin_ != nullptr) {
            destroy_plugin_(plugin_);
            plugin_ = nullptr;
        }
        if (library_handle_ != nullptr) {
            ::dlclose(library_handle_);
            library_handle_ = nullptr;
        }
    }

    std::vector<ToolDefinition> ListTools() const override {
        return plugin_->ListTools();
    }

    bool CallTool(const std::string& name,
                  const nlohmann::json& arguments,
                  ToolCallResult& result) const override {
        return plugin_->CallTool(name, arguments, result);
    }

private:
    void* library_handle_ = nullptr;
    std::string plugin_id_;
    ToolPlugin* plugin_ = nullptr;
    void (*destroy_plugin_)(ToolPlugin*) = nullptr;
};

// 把 dlerror 的文本包装成更适合上层打印的错误。
std::string FormatDlError(const std::string& prefix) {
    const char* dl_error = ::dlerror();
    if (dl_error == nullptr) {
        return prefix;
    }
    return prefix + dl_error;
}

// 加载单个 .so 插件并返回元数据与包装后的 ToolPlugin 对象。
bool LoadSinglePlugin(const fs::path& plugin_path,
                      bool include_test_plugins,
                      bool& loaded_filesystem,
                      std::unique_ptr<ToolPlugin>& wrapped_plugin,
                      std::string& error_message) {
    wrapped_plugin.reset();

    void* library_handle = ::dlopen(plugin_path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (library_handle == nullptr) {
        error_message = FormatDlError("Failed to dlopen plugin: ");
        return false;
    }

    ::dlerror();
    auto get_api = reinterpret_cast<GetDynamicToolPluginApiFn>(
        ::dlsym(library_handle, "local_mcp_get_tool_plugin_api"));
    if (get_api == nullptr) {
        error_message = FormatDlError("Plugin is missing local_mcp_get_tool_plugin_api: ");
        ::dlclose(library_handle);
        return false;
    }

    const DynamicToolPluginApi* api = get_api();
    if (api == nullptr) {
        error_message = "Plugin returned a null DynamicToolPluginApi.";
        ::dlclose(library_handle);
        return false;
    }
    if (api->api_version != kDynamicToolPluginApiVersion) {
        std::ostringstream oss;
        oss << "Plugin API version mismatch for " << plugin_path.filename().string()
            << ": expected " << kDynamicToolPluginApiVersion
            << ", got " << api->api_version << ".";
        error_message = oss.str();
        ::dlclose(library_handle);
        return false;
    }
    if (api->plugin_id == nullptr || *api->plugin_id == '\0') {
        error_message = "Plugin metadata is missing plugin_id.";
        ::dlclose(library_handle);
        return false;
    }
    if (api->create_plugin == nullptr || api->destroy_plugin == nullptr) {
        error_message = "Plugin metadata is missing create/destroy hooks.";
        ::dlclose(library_handle);
        return false;
    }

    if (api->is_test_plugin && !include_test_plugins) {
        ::dlclose(library_handle);
        return true;
    }

    ToolPlugin* plugin = api->create_plugin();
    if (plugin == nullptr) {
        error_message = "Plugin create_plugin() returned null.";
        ::dlclose(library_handle);
        return false;
    }

    if (std::string(api->plugin_id) == "filesystem") {
        loaded_filesystem = true;
    }

    wrapped_plugin = std::make_unique<DynamicToolPluginAdapter>(
        library_handle,
        api->plugin_id,
        plugin,
        api->destroy_plugin);
    return true;
}

}  // namespace

// 解析当前可执行文件所在目录，供 server 确定 plugins/ 的扫描根目录。
bool ResolveExecutableDir(fs::path& executable_dir,
                          std::string& error_message) {
    char buffer[PATH_MAX];
    const ssize_t size = ::readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
    if (size <= 0) {
        error_message = "Failed to resolve /proc/self/exe.";
        return false;
    }

    buffer[size] = '\0';
    executable_dir = fs::path(buffer).parent_path();
    return true;
}

// 扫描插件目录并把符合条件的 .so tools 插件加载进 PluginRegistry。
bool LoadDynamicToolPlugins(const fs::path& plugins_dir,
                            bool include_test_plugins,
                            PluginRegistry& registry,
                            std::string& error_message) {
    std::error_code ec;
    if (!fs::exists(plugins_dir, ec) || ec) {
        error_message = "Dynamic plugin directory does not exist: " + plugins_dir.string();
        return false;
    }
    if (!fs::is_directory(plugins_dir, ec) || ec) {
        error_message = "Dynamic plugin path is not a directory: " + plugins_dir.string();
        return false;
    }

    std::vector<fs::path> plugin_paths;
    for (fs::directory_iterator it(plugins_dir, ec), end; it != end; it.increment(ec)) {
        if (ec) {
            error_message = "Failed while scanning plugin directory.";
            return false;
        }
        if (!it->is_regular_file(ec) || ec) {
            ec.clear();
            continue;
        }
        if (it->path().extension() == ".so") {
            plugin_paths.push_back(it->path());
        }
    }

    if (plugin_paths.empty()) {
        error_message = "No dynamic plugins were found in: " + plugins_dir.string();
        return false;
    }

    std::sort(plugin_paths.begin(), plugin_paths.end());

    bool loaded_filesystem = false;
    for (const auto& plugin_path : plugin_paths) {
        std::unique_ptr<ToolPlugin> plugin;
        if (!LoadSinglePlugin(plugin_path,
                              include_test_plugins,
                              loaded_filesystem,
                              plugin,
                              error_message)) {
            return false;
        }
        if (!plugin) {
            continue;
        }
        if (!registry.RegisterPlugin(std::move(plugin), error_message)) {
            return false;
        }
    }

    if (!loaded_filesystem) {
        error_message =
            "Core filesystem plugin was not loaded from dynamic plugins directory.";
        return false;
    }
    return true;
}

}  // namespace local_mcp
