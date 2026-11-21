// 参数解析单元测试（CLI-01）。不启动进程、不碰 WebView2。
// 编译与运行见 tests/run-native-tests.ps1（-mconsole 单独成测试程序）。

#include "../native/cli_options.h"

#include <windows.h>

#include <cstdio>
#include <cstring>
#include <string>

namespace
{

int g_failures = 0;
int g_checks = 0;

void Check(bool condition, const char* what)
{
    ++g_checks;
    if (!condition)
    {
        ++g_failures;
        std::printf("FAIL: %s\n", what);
    }
}

inkstone::CliParseResult Parse(std::initializer_list<const wchar_t*> arguments)
{
    return inkstone::ParseCommandLine(
        std::vector<std::wstring>(arguments.begin(), arguments.end()));
}

bool FailedWith(const inkstone::CliParseResult& result, const wchar_t* fragment)
{
    return !result.ok && result.error.find(fragment) != std::wstring::npos;
}

void WriteTestFile(const std::filesystem::path& path, const char* content)
{
    HANDLE file = CreateFileW(
        path.c_str(),
        GENERIC_WRITE,
        0,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (file == INVALID_HANDLE_VALUE)
    {
        return;
    }
    DWORD written = 0;
    WriteFile(file, content, static_cast<DWORD>(std::strlen(content)), &written, nullptr);
    CloseHandle(file);
}

void TestNoArguments()
{
    const auto result = Parse({});
    Check(result.ok, "no arguments should parse");
    Check(result.invocation.action == inkstone::CliAction::Gui,
          "no arguments means GUI mode");
}

void TestHelpAndVersion()
{
    for (const wchar_t* flag : {L"--help", L"-h", L"/?"})
    {
        const auto result = Parse({flag});
        Check(result.ok && result.invocation.action == inkstone::CliAction::Help,
              "help flags resolve to Help");
    }
    for (const wchar_t* flag : {L"--version", L"-V"})
    {
        const auto result = Parse({flag});
        Check(result.ok && result.invocation.action == inkstone::CliAction::Version,
              "version flags resolve to Version");
    }
    // 帮助与版本优先于其余参数
    const auto mixed = Parse({L"convert", L"a.md", L"--help"});
    Check(mixed.invocation.action == inkstone::CliAction::Help,
          "help wins over other arguments");
}

void TestGuiOpen()
{
    const auto result = Parse({L"notes.md"});
    Check(result.ok, "single path parses");
    Check(result.invocation.action == inkstone::CliAction::GuiOpen,
          "single path means GUI open");
    Check(result.invocation.openPath == L"notes.md", "open path kept");

    Check(FailedWith(Parse({L"--nope"}), L"--nope"), "unknown flag rejected");
    Check(FailedWith(Parse({L"-x"}), L"-x"), "unknown short flag rejected");
    Check(FailedWith(Parse({L"a.md", L"b.md"}), L"convert"),
          "two paths rejected with convert hint");
}

void TestConvertDefaults()
{
    const auto result = Parse({L"convert", L"notes.md"});
    Check(result.ok, "convert with one input parses");
    const auto& options = result.invocation.options;
    Check(options.inputs.size() == 1 && options.inputs[0] == L"notes.md",
          "input collected");
    Check(options.theme == L"classic", "default theme");
    Check(options.accent == L"cinnabar", "default accent");
    Check(options.paper == L"a4", "default paper");
    Check(options.orientation == L"portrait", "default orientation");
    Check(options.margin == L"normal", "default margin");
    Check(options.timeoutSeconds == 120, "default timeout");
    Check(!options.json && !options.quiet, "default output flags off");
    Check(!options.noOverwrite && !options.strict, "default behaviour flags off");
}

void TestOptionValues()
{
    const auto good = Parse(
        {L"convert", L"a.md", L"--theme", L"technical", L"--accent", L"turquoise",
         L"--paper", L"letter", L"--orientation", L"landscape", L"--margin", L"wide",
         L"--timeout", L"30"});
    Check(good.ok, "all valid values parse");
    Check(good.invocation.options.theme == L"technical", "theme applied");
    Check(good.invocation.options.accent == L"turquoise", "accent applied");
    Check(good.invocation.options.paper == L"letter", "paper applied");
    Check(good.invocation.options.orientation == L"landscape", "orientation applied");
    Check(good.invocation.options.margin == L"wide", "margin applied");
    Check(good.invocation.options.timeoutSeconds == 30, "timeout applied");

    Check(FailedWith(Parse({L"convert", L"a.md", L"--theme", L"nope"}), L"nope"),
          "invalid theme rejected");
    Check(FailedWith(Parse({L"convert", L"a.md", L"--accent", L"nope"}), L"nope"),
          "invalid accent rejected");
    Check(FailedWith(Parse({L"convert", L"a.md", L"--paper", L"a3"}), L"a3"),
          "invalid paper rejected");
    Check(FailedWith(Parse({L"convert", L"a.md", L"--orientation", L"sideways"}), L"sideways"),
          "invalid orientation rejected");
    Check(FailedWith(Parse({L"convert", L"a.md", L"--margin", L"huge"}), L"huge"),
          "invalid margin rejected");
    Check(FailedWith(Parse({L"convert", L"a.md", L"--timeout", L"0"}), L"timeout"),
          "zero timeout rejected");
    Check(FailedWith(Parse({L"convert", L"a.md", L"--timeout", L"-5"}), L"timeout"),
          "negative timeout rejected");
    Check(FailedWith(Parse({L"convert", L"a.md", L"--timeout", L"abc"}), L"abc"),
          "non-numeric timeout rejected");
}

void TestInlineValuesAndFlags()
{
    const auto inlineForm = Parse(
        {L"convert", L"a.md", L"--theme=academic", L"--paper=letter", L"--timeout=5"});
    Check(inlineForm.ok, "--key=value parses");
    Check(inlineForm.invocation.options.theme == L"academic", "inline theme applied");
    Check(inlineForm.invocation.options.paper == L"letter", "inline paper applied");
    Check(inlineForm.invocation.options.timeoutSeconds == 5, "inline timeout applied");

    const auto flags = Parse(
        {L"convert", L"a.md", L"--landscape", L"--no-overwrite", L"--strict",
         L"--json", L"-q"});
    Check(flags.ok, "flags parse");
    Check(flags.invocation.options.orientation == L"landscape", "--landscape shorthand");
    Check(flags.invocation.options.noOverwrite, "--no-overwrite applied");
    Check(flags.invocation.options.strict, "--strict applied");
    Check(flags.invocation.options.json, "--json applied");
    Check(flags.invocation.options.quiet, "-q applied");

    const auto quiet = Parse({L"convert", L"a.md", L"--quiet"});
    Check(quiet.invocation.options.quiet, "--quiet applied");

    // 开关选项不接受内联取值
    Check(FailedWith(Parse({L"convert", L"a.md", L"--json=1"}), L"--json"),
          "--json=1 rejected");
    Check(FailedWith(Parse({L"convert", L"a.md", L"--landscape=1"}), L"--landscape"),
          "--landscape=1 rejected");

    // 后出现的 --orientation 覆盖 --landscape 简写
    const auto order = Parse(
        {L"convert", L"a.md", L"--landscape", L"--orientation", L"portrait"});
    Check(order.invocation.options.orientation == L"portrait",
          "explicit orientation overrides shorthand");
}

void TestTerminatorAndMissingValues()
{
    const auto terminated = Parse({L"convert", L"--", L"-weird.md"});
    Check(terminated.ok, "-- terminator parses");
    Check(terminated.invocation.options.inputs.size() == 1 &&
              terminated.invocation.options.inputs[0] == L"-weird.md",
          "path after -- is an input, not a flag");

    Check(FailedWith(Parse({L"convert", L"a.md", L"--theme"}), L"--theme"),
          "missing value rejected");
    Check(FailedWith(Parse({L"convert", L"a.md", L"-o"}), L"-o"),
          "missing -o value rejected");
    Check(FailedWith(Parse({L"convert", L"a.md", L"--bad"}), L"--bad"),
          "unknown option rejected");
    Check(FailedWith(Parse({L"convert"}), L"convert"),
          "convert without input rejected");
}

void TestOutputConflicts()
{
    Check(FailedWith(Parse({L"convert", L"a.md", L"b.md", L"-o", L"x.pdf"}), L"-o"),
          "-o with multiple inputs rejected");
    Check(FailedWith(
              Parse({L"convert", L"a.md", L"-o", L"x.pdf", L"--out-dir", L"d"}), L"--out-dir"),
          "-o with --out-dir rejected");

    const auto outDir = Parse({L"convert", L"a.md", L"--out-dir", L"D:\\out"});
    Check(outDir.ok && outDir.invocation.options.outDir == L"D:\\out",
          "--out-dir accepted");
}

void TestAccentHex()
{
    Check(inkstone::AccentHex(L"cinnabar") == L"#b3422f", "cinnabar maps to hex");
    Check(inkstone::AccentHex(L"turquoise") == L"#2f6f64", "turquoise maps to hex");
    Check(inkstone::AccentHex(L"indigo") == L"#315b7d", "indigo maps to hex");
    Check(inkstone::AccentHex(L"rosewood") == L"#73556f", "rosewood maps to hex");
    Check(inkstone::AccentHex(L"amber") == L"#98631b", "amber maps to hex");
    Check(inkstone::AccentHex(L"#AABBCC") == L"#aabbcc", "hex lowercased");
    Check(inkstone::AccentHex(L"#abc").empty(), "short hex rejected");
    Check(inkstone::AccentHex(L"#gggggg").empty(), "non-hex digits rejected");
    Check(inkstone::AccentHex(L"nope").empty(), "unknown name rejected");
    Check(inkstone::AccentHex(L"#b3422f") == L"#b3422f", "hex passes through");
}

void TestDeriveOutputPath()
{
    const auto base = Parse({L"convert", L"D:\\docs\\notes.md"});
    Check(inkstone::DeriveOutputPath(L"D:\\docs\\notes.md", base.invocation.options) ==
              L"D:\\docs\\notes.pdf",
          "output derives next to input");

    const auto outDir = Parse({L"convert", L"D:\\docs\\notes.md", L"--out-dir", L"D:\\out"});
    Check(inkstone::DeriveOutputPath(L"D:\\docs\\notes.md", outDir.invocation.options) ==
              L"D:\\out\\notes.pdf",
          "output uses --out-dir");

    const auto explicitOutput = Parse(
        {L"convert", L"D:\\docs\\notes.md", L"-o", L"D:\\x\\custom.pdf"});
    Check(inkstone::DeriveOutputPath(
              L"D:\\docs\\notes.md", explicitOutput.invocation.options) ==
              L"D:\\x\\custom.pdf",
          "output honours -o");

    const auto relative = Parse({L"convert", L"notes.md"});
    Check(inkstone::DeriveOutputPath(L"notes.md", relative.invocation.options) ==
              L"notes.pdf",
          "relative input derives relative output");

    const auto markdownExtension = Parse({L"convert", L"D:\\docs\\a.markdown"});
    Check(inkstone::DeriveOutputPath(
              L"D:\\docs\\a.markdown", markdownExtension.invocation.options) ==
              L"D:\\docs\\a.pdf",
          ".markdown becomes .pdf");
}

void TestWildcards()
{
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / L"inkstone-cli-options-test";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    WriteTestFile(root / L"a.md", "a");
    WriteTestFile(root / L"b.md", "b");
    WriteTestFile(root / L"c.txt", "c");
    std::filesystem::create_directories(root / L"sub.md", error);

    bool hadWildcard = false;
    const auto two = inkstone::ExpandWildcards(root / L"*.md", hadWildcard);
    Check(hadWildcard, "wildcard detected");
    Check(two.size() == 2, "*.md matches two files, not the directory");

    const auto question = inkstone::ExpandWildcards(root / L"?.md", hadWildcard);
    Check(question.size() == 2, "? matches single character");

    const auto text = inkstone::ExpandWildcards(root / L"*.txt", hadWildcard);
    Check(text.size() == 1, "*.txt matches one file");

    const auto none = inkstone::ExpandWildcards(root / L"*.zzz", hadWildcard);
    Check(hadWildcard && none.empty(), "no match returns empty");

    const auto plain = inkstone::ExpandWildcards(root / L"a.md", hadWildcard);
    Check(!hadWildcard && plain.size() == 1, "plain path passes through");

    // 解析阶段：通配符零匹配是用法错误
    const std::wstring zeroPattern = (root / L"*.zzz").wstring();
    Check(FailedWith(
              inkstone::ParseCommandLine(std::vector<std::wstring>{L"convert", zeroPattern}),
              L"*.zzz"),
          "zero-match wildcard rejected at parse time");
    // 有匹配时通过
    const std::wstring matchPattern = (root / L"*.md").wstring();
    const auto matched = inkstone::ParseCommandLine(
        std::vector<std::wstring>{L"convert", matchPattern});
    Check(matched.ok, "wildcard with matches parses");

    std::filesystem::remove_all(root, error);
}

} // namespace

int main()
{
    TestNoArguments();
    TestHelpAndVersion();
    TestGuiOpen();
    TestConvertDefaults();
    TestOptionValues();
    TestInlineValuesAndFlags();
    TestTerminatorAndMissingValues();
    TestOutputConflicts();
    TestAccentHex();
    TestDeriveOutputPath();
    TestWildcards();

    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
