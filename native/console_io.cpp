#include "console_io.h"

#include <windows.h>

#include <cstdio>

namespace inkstone
{
namespace
{

bool HandleIsConsole(HANDLE handle)
{
    return handle != nullptr &&
           handle != INVALID_HANDLE_VALUE &&
           GetFileType(handle) == FILE_TYPE_CHAR;
}

bool HandleIsRedirected(HANDLE handle)
{
    if (handle == nullptr || handle == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    const DWORD type = GetFileType(handle);
    return type == FILE_TYPE_PIPE || type == FILE_TYPE_DISK;
}

} // namespace

std::string WideToUtf8(const std::wstring& text)
{
    if (text.empty())
    {
        return {};
    }
    const int size = WideCharToMultiByte(
        CP_UTF8,
        0,
        text.c_str(),
        static_cast<int>(text.size()),
        nullptr,
        0,
        nullptr,
        nullptr);
    if (size <= 0)
    {
        return {};
    }
    std::string utf8(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(
        CP_UTF8,
        0,
        text.c_str(),
        static_cast<int>(text.size()),
        utf8.data(),
        size,
        nullptr,
        nullptr);
    return utf8;
}

std::wstring Utf8ToWide(const std::string& utf8)
{
    if (utf8.empty())
    {
        return {};
    }
    const int size = MultiByteToWideChar(
        CP_UTF8,
        0,
        utf8.c_str(),
        static_cast<int>(utf8.size()),
        nullptr,
        0);
    if (size <= 0)
    {
        return {};
    }
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(
        CP_UTF8,
        0,
        utf8.c_str(),
        static_cast<int>(utf8.size()),
        wide.data(),
        size);
    return wide;
}

void AttachConsoleForOutput()
{
    const HANDLE stdoutHandle = GetStdHandle(STD_OUTPUT_HANDLE);
    if (HandleIsRedirected(stdoutHandle))
    {
        // 被脚本、CI 或其他程序以子进程调用：直接写句柄即可。
        return;
    }
    if (GetConsoleWindow() == nullptr && AttachConsole(ATTACH_PARENT_PROCESS))
    {
        FILE* ignored = nullptr;
        freopen_s(&ignored, "CONOUT$", "w", stdout);
        freopen_s(&ignored, "CONOUT$", "w", stderr);
    }
}

void WriteStdOut(const std::wstring& text)
{
    const HANDLE handle = GetStdHandle(STD_OUTPUT_HANDLE);
    if (HandleIsConsole(handle))
    {
        DWORD written = 0;
        WriteConsoleW(
            handle,
            text.c_str(),
            static_cast<DWORD>(text.size()),
            &written,
            nullptr);
        return;
    }
    const std::string utf8 = WideToUtf8(text);
    std::fwrite(utf8.data(), 1, utf8.size(), stdout);
    std::fflush(stdout);
}

void WriteStdError(const std::wstring& text)
{
    const HANDLE handle = GetStdHandle(STD_ERROR_HANDLE);
    if (HandleIsConsole(handle))
    {
        DWORD written = 0;
        WriteConsoleW(
            handle,
            text.c_str(),
            static_cast<DWORD>(text.size()),
            &written,
            nullptr);
        return;
    }
    const std::string utf8 = WideToUtf8(text);
    std::fwrite(utf8.data(), 1, utf8.size(), stderr);
    std::fflush(stderr);
}

std::string JsonEscape(const std::string& utf8)
{
    std::string escaped;
    escaped.reserve(utf8.size() + 8);
    for (const char character : utf8)
    {
        switch (character)
        {
        case '"':
            escaped += "\\\"";
            break;
        case '\\':
            escaped += "\\\\";
            break;
        case '\b':
            escaped += "\\b";
            break;
        case '\f':
            escaped += "\\f";
            break;
        case '\n':
            escaped += "\\n";
            break;
        case '\r':
            escaped += "\\r";
            break;
        case '\t':
            escaped += "\\t";
            break;
        default:
            if (static_cast<unsigned char>(character) < 0x20)
            {
                char buffer[8];
                std::snprintf(buffer, sizeof(buffer), "\\u%04x", character);
                escaped += buffer;
            }
            else
            {
                escaped.push_back(character);
            }
        }
    }
    return escaped;
}

} // namespace inkstone
