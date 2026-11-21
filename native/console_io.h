#pragma once

// 控制台输出（CLI-05）。GUI 子系统进程默认没有控制台，见 CLI_PLAN.md 4.1：
// 标准句柄已被重定向（管道/文件）时直接写；否则 AttachConsole 到父进程，
// 交互式终端才能拿到输出。写入真实控制台用 WriteConsoleW 保证中文不受
// 代码页影响，写入管道或文件用无 BOM 的 UTF-8。

#include <string>

namespace inkstone
{

void AttachConsoleForOutput();
void WriteStdOut(const std::wstring& text);
void WriteStdError(const std::wstring& text);

// 转义 UTF-8 字符串供嵌入 JSON（反斜杠、引号、控制字符）。
std::string JsonEscape(const std::string& utf8);

// 宽字符转 UTF-8。输出 JSON 时需要。
std::string WideToUtf8(const std::wstring& text);

// UTF-8 转宽字符。把 JSON 文本交回 WriteStdOut 时需要。
std::wstring Utf8ToWide(const std::string& utf8);

} // namespace inkstone
