#pragma once

// 命令行解析（CLI-01）。只依赖标准库与 Win32 文件查找，可单独编译测试。
// 用法错误一律在这里拒绝：未知选项、缺少取值、非法取值。

#include <filesystem>
#include <string>
#include <vector>

namespace inkstone
{

enum class CliAction
{
    Gui,       // 无参数：打开界面（现有行为）
    GuiOpen,   // 单个位置参数：打开界面并载入该文稿 [CLI-02]
    Convert,   // convert 子命令：无界面转换 [CLI-03/06]
    Help,      // --help / -h / /?
    Version    // --version / -V
};

struct CliOptions
{
    // convert 专用
    std::vector<std::wstring> inputs; // 原始输入模式，可含 * 与 ?
    std::wstring output;              // -o，仅单输入可用
    std::wstring outDir;              // --out-dir，多输入使用
    std::wstring theme = L"classic";
    std::wstring accent = L"cinnabar";
    std::wstring paper = L"a4";
    std::wstring orientation = L"portrait";
    std::wstring margin = L"normal";
    bool noOverwrite = false;
    bool strict = false;
    int timeoutSeconds = 120;

    // 通用
    bool json = false;
    bool quiet = false;
};

struct CliInvocation
{
    CliAction action = CliAction::Gui;
    CliOptions options;
    std::wstring openPath; // GuiOpen 时有效
};

// 解析命令行（不含 argv[0]，即标准 argv 语义）。成功时 ok=true；
// 失败时 ok=false 且 error 为一行原因（调用方补「使用 --help 查看用法」
// 后以退出码 2 结束）。
struct CliParseResult
{
    bool ok = false;
    CliInvocation invocation;
    std::wstring error;
};

CliParseResult ParseCommandLine(const std::vector<std::wstring>& arguments);

// 强调色名字 → #rrggbb。不在表中且不是 #rrggbb 的取值由解析阶段拒绝。
std::wstring AccentHex(const std::wstring& nameOrHex);

// 展开文件名里的 * 与 ?（不递归）。matched 指示是否含通配符且命中文件。
std::vector<std::filesystem::path> ExpandWildcards(
    const std::filesystem::path& pattern,
    bool& hadWildcard);

// 推导输出路径：-o 原样使用；否则取 --out-dir 或输入所在目录，
// 换为同名 .pdf。相对输入得到相对输出，调用方再按需 absolute 化。
std::filesystem::path DeriveOutputPath(
    const std::filesystem::path& input,
    const CliOptions& options);

std::wstring HelpText();
std::wstring VersionText();

} // namespace inkstone
