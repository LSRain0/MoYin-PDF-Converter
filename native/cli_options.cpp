#include "cli_options.h"

#include <windows.h>

#include <algorithm>
#include <cctype>

#include "version.h"

namespace inkstone
{
namespace
{

constexpr wchar_t kThemes[][16] = {
    L"classic", L"minimal", L"academic", L"business", L"editorial", L"technical"};
constexpr wchar_t kPapers[][16] = {L"a4", L"letter"};
constexpr wchar_t kOrientations[][16] = {L"portrait", L"landscape"};
constexpr wchar_t kMargins[][16] = {L"normal", L"narrow", L"wide"};

struct AccentEntry
{
    const wchar_t* name;
    const wchar_t* hex;
};

// 取值与 web/index.html 的 color-swatch data-value 完全一致。
constexpr AccentEntry kAccents[] = {
    {L"cinnabar", L"#b3422f"},
    {L"turquoise", L"#2f6f64"},
    {L"indigo", L"#315b7d"},
    {L"rosewood", L"#73556f"},
    {L"amber", L"#98631b"}};

template <std::size_t N>
bool IsOneOf(const std::wstring& value, const wchar_t (&table)[N][16])
{
    for (const auto& entry : table)
    {
        if (value == entry)
        {
            return true;
        }
    }
    return false;
}

CliParseResult Fail(const std::wstring& message)
{
    CliParseResult result;
    result.ok = false;
    result.error = message;
    return result;
}

CliParseResult Succeed(CliAction action)
{
    CliParseResult result;
    result.ok = true;
    result.invocation.action = action;
    return result;
}

CliParseResult ParseConvert(const std::vector<std::wstring>& arguments)
{
    CliParseResult result = Succeed(CliAction::Convert);
    CliOptions& options = result.invocation.options;

    bool terminated = false; // -- 之后全部视为输入路径
    for (std::size_t index = 1; index < arguments.size(); ++index)
    {
        const std::wstring argument = arguments[index];

        if (!terminated && argument == L"--")
        {
            terminated = true;
            continue;
        }

        const bool looksLikeOption = !terminated &&
                                     argument.size() > 1 &&
                                     argument[0] == L'-';
        if (!looksLikeOption)
        {
            options.inputs.push_back(argument);
            continue;
        }

        std::wstring name = argument;
        std::wstring inlineValue;
        bool hasInlineValue = false;
        const auto equals = argument.find(L'=');
        if (equals != std::wstring::npos)
        {
            name = argument.substr(0, equals);
            inlineValue = argument.substr(equals + 1);
            hasInlineValue = true;
        }

        // 取值型选项：支持 --key value 与 --key=value
        auto takeValue = [&](std::wstring& value) -> bool {
            if (hasInlineValue)
            {
                value = inlineValue;
                return true;
            }
            if (index + 1 >= arguments.size())
            {
                return false;
            }
            value = arguments[++index];
            return true;
        };

        // 开关型选项：不接受内联取值
        auto rejectInline = [&]() -> bool {
            return !hasInlineValue;
        };

        if (name == L"-o" || name == L"--output")
        {
            if (!takeValue(options.output) || options.output.empty())
            {
                return Fail(L"选项 " + name + L" 缺少取值");
            }
        }
        else if (name == L"--out-dir")
        {
            if (!takeValue(options.outDir) || options.outDir.empty())
            {
                return Fail(L"选项 " + name + L" 缺少取值");
            }
        }
        else if (name == L"--theme")
        {
            std::wstring value;
            if (!takeValue(value))
            {
                return Fail(L"选项 --theme 缺少取值。");
            }
            if (!IsOneOf(value, kThemes))
            {
                return Fail(L"未知主题：" + value);
            }
            options.theme = value;
        }
        else if (name == L"--accent")
        {
            std::wstring value;
            if (!takeValue(value))
            {
                return Fail(L"选项 --accent 缺少取值。");
            }
            if (AccentHex(value).empty())
            {
                return Fail(L"未知强调色：" + value +
                            L"（可用 cinnabar、turquoise、indigo、rosewood、amber 或 #rrggbb）");
            }
            options.accent = value;
        }
        else if (name == L"--paper")
        {
            std::wstring value;
            if (!takeValue(value))
            {
                return Fail(L"选项 --paper 缺少取值。");
            }
            if (!IsOneOf(value, kPapers))
            {
                return Fail(L"未知纸张规格：" + value);
            }
            options.paper = value;
        }
        else if (name == L"--orientation")
        {
            std::wstring value;
            if (!takeValue(value))
            {
                return Fail(L"选项 --orientation 缺少取值。");
            }
            if (!IsOneOf(value, kOrientations))
            {
                return Fail(L"未知页面方向：" + value);
            }
            options.orientation = value;
        }
        else if (name == L"--landscape")
        {
            if (!rejectInline())
            {
                return Fail(L"开关选项 --landscape 不接受取值。");
            }
            options.orientation = L"landscape";
        }
        else if (name == L"--margin")
        {
            std::wstring value;
            if (!takeValue(value))
            {
                return Fail(L"选项 --margin 缺少取值。");
            }
            if (!IsOneOf(value, kMargins))
            {
                return Fail(L"未知页边距档位：" + value);
            }
            options.margin = value;
        }
        else if (name == L"--timeout")
        {
            std::wstring value;
            if (!takeValue(value))
            {
                return Fail(L"选项 --timeout 缺少取值。");
            }
            const bool digitsOnly = !value.empty() &&
                value.find_first_not_of(L"0123456789") == std::wstring::npos;
            if (!digitsOnly)
            {
                return Fail(L"--timeout 需要正整数秒：" + value);
            }
            options.timeoutSeconds = std::stoi(value);
            if (options.timeoutSeconds <= 0)
            {
                return Fail(L"--timeout 需要正整数秒：" + value);
            }
        }
        else if (name == L"--no-overwrite")
        {
            if (!rejectInline())
            {
                return Fail(L"开关选项 --no-overwrite 不接受取值。");
            }
            options.noOverwrite = true;
        }
        else if (name == L"--strict")
        {
            if (!rejectInline())
            {
                return Fail(L"开关选项 --strict 不接受取值。");
            }
            options.strict = true;
        }
        else if (name == L"--json")
        {
            if (!rejectInline())
            {
                return Fail(L"开关选项 --json 不接受取值。");
            }
            options.json = true;
        }
        else if (name == L"-q" || name == L"--quiet")
        {
            if (!rejectInline())
            {
                return Fail(L"开关选项 " + name + L" 不接受取值。");
            }
            options.quiet = true;
        }
        else
        {
            return Fail(L"未知选项：" + name);
        }
    }

    if (options.inputs.empty())
    {
        return Fail(L"convert 需要至少一个输入文件");
    }
    if (!options.output.empty() && options.inputs.size() > 1)
    {
        return Fail(L"-o/--output 只能用于单个输入；多个输入请用 --out-dir。");
    }
    if (!options.output.empty() && !options.outDir.empty())
    {
        return Fail(L"-o/--output 与 --out-dir 不能同时使用");
    }

    // 通配符零匹配按用法错误处理：模式写错与文件缺失是两类问题。
    for (const auto& input : options.inputs)
    {
        bool hadWildcard = false;
        const auto expanded = ExpandWildcards(std::filesystem::path(input), hadWildcard);
        if (hadWildcard && expanded.empty())
        {
            return Fail(L"通配符没有匹配到任何文件：" + input);
        }
    }

    return result;
}

} // namespace

std::wstring AccentHex(const std::wstring& nameOrHex)
{
    for (const auto& entry : kAccents)
    {
        if (nameOrHex == entry.name)
        {
            return entry.hex;
        }
    }

    if (nameOrHex.size() == 7 && nameOrHex[0] == L'#')
    {
        for (std::size_t index = 1; index < nameOrHex.size(); ++index)
        {
            if (!std::iswxdigit(nameOrHex[index]))
            {
                return {};
            }
        }
        std::wstring lower = nameOrHex;
        std::transform(
            lower.begin(), lower.end(), lower.begin(),
            [](wchar_t character) { return std::towlower(character); });
        return lower;
    }
    return {};
}

std::vector<std::filesystem::path> ExpandWildcards(
    const std::filesystem::path& pattern,
    bool& hadWildcard)
{
    hadWildcard = false;
    const std::wstring filename = pattern.filename().wstring();
    if (filename.find(L'*') == std::wstring::npos &&
        filename.find(L'?') == std::wstring::npos)
    {
        return {pattern};
    }
    hadWildcard = true;

    WIN32_FIND_DATAW findData{};
    HANDLE find = FindFirstFileExW(
        pattern.c_str(),
        FindExInfoBasic,
        &findData,
        FindExSearchNameMatch,
        nullptr,
        0);
    if (find == INVALID_HANDLE_VALUE)
    {
        return {};
    }

    const std::filesystem::path directory = pattern.parent_path();
    std::vector<std::filesystem::path> results;
    do
    {
        if (findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            continue;
        }
        results.push_back(directory / findData.cFileName);
    } while (FindNextFileW(find, &findData));
    FindClose(find);

    std::sort(results.begin(), results.end());
    return results;
}

CliParseResult ParseCommandLine(const std::vector<std::wstring>& arguments)
{
    if (arguments.empty())
    {
        return Succeed(CliAction::Gui);
    }

    // 帮助与版本优先：任何位置出现都立即响应，不校验其余参数。
    for (const auto& argument : arguments)
    {
        if (argument == L"--help" || argument == L"-h" || argument == L"/?")
        {
            return Succeed(CliAction::Help);
        }
        if (argument == L"--version" || argument == L"-V")
        {
            return Succeed(CliAction::Version);
        }
    }

    if (arguments[0] == L"convert")
    {
        return ParseConvert(arguments);
    }

    // 无子命令：单个参数留给「打开界面并载入」，多个参数按用法错误处理
    // （批量转换是 convert 的职责）。以 - 开头的是未知选项，不静默忽略。
    if (arguments.size() == 1)
    {
        const std::wstring& first = arguments[0];
        if (first.size() > 1 && first[0] == L'-')
        {
            return Fail(L"未知选项：" + first);
        }
        CliParseResult result = Succeed(CliAction::GuiOpen);
        result.invocation.openPath = first;
        return result;
    }

    return Fail(L"只能指定一个文稿文件；批量转换请使用 convert 子命令");
}

std::filesystem::path DeriveOutputPath(
    const std::filesystem::path& input,
    const CliOptions& options)
{
    if (!options.output.empty())
    {
        return std::filesystem::path(options.output);
    }
    const std::filesystem::path directory = options.outDir.empty()
        ? input.parent_path()
        : std::filesystem::path(options.outDir);
    return directory / input.filename().replace_extension(L".pdf");
}

std::wstring VersionText()
{
    return std::wstring(L"墨印 InkstonePdf ") + INKSTONE_VERSION_W + L"\n";
}

std::wstring HelpText()
{
    return
        L"墨印 InkstonePdf " INKSTONE_VERSION_W L" — Markdown 转 PDF\n"
        L"\n"
        L"用法：\n"
        L"  InkstonePdf.exe                          打开界面\n"
        L"  InkstonePdf.exe <文件.md>                打开界面并载入该文稿\n"
        L"  InkstonePdf.exe convert <输入...> [选项]  无界面转换\n"
        L"  InkstonePdf.exe --help | -h | /?         显示帮助\n"
        L"  InkstonePdf.exe --version | -V           显示版本\n"
        L"\n"
        L"convert 选项：\n"
        L"  -o, --output <路径>      输出文件（仅单输入；默认为输入同目录同名 .pdf）\n"
        L"      --out-dir <目录>     输出目录（多输入使用；不存在则创建）\n"
        L"      --theme <名称>       classic minimal academic business editorial technical\n"
        L"      --accent <颜色>      cinnabar turquoise indigo rosewood amber 或 #rrggbb\n"
        L"      --paper <规格>       a4 letter\n"
        L"      --orientation <方向> portrait landscape（--landscape 为简写）\n"
        L"      --margin <档位>      normal narrow wide\n"
        L"      --no-overwrite       输出已存在时该文件判失败\n"
        L"      --strict             有图片、公式、图表未渲染时判失败\n"
        L"      --timeout <秒>       单个文件的上限（默认 120）\n"
        L"      --json               stdout 只输出一行 JSON 结果\n"
        L"  -q, --quiet              只输出错误\n"
        L"\n"
        L"退出码：\n"
        L"  0 全部成功  1 转换失败  2 用法错误  3 输入不存在或扩展名不支持\n"
        L"  4 输出不可写  5 WebView2 Runtime 缺失  6 超时  7 --strict 下有内容未渲染\n"
        L"\n"
        L"输入支持 .md、.markdown、.txt；文件名可含 * 与 ? 通配符。\n";
}

} // namespace inkstone
