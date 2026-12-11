#include <windows.h>
#include <commdlg.h>
#include <ole2.h>
#include <shellapi.h>
#include <shlwapi.h>

#include <WebView2.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "cli_options.h"
#include "console_io.h"
#include "resources.h"
#include "version.h"

namespace
{
constexpr wchar_t kWindowClassName[] = L"InkstonePdfNativeWindow";
constexpr wchar_t kWindowTitle[] = L"墨印 · Markdown 转 PDF";
constexpr wchar_t kWebView2Version[] = L"1.0.4078.44";
constexpr UINT_PTR kCliWatchdogTimerId = 0x5750; // 'WP'

void WriteHeadlessError(const std::wstring& message)
{
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / L"inkstone-headless-error.txt";
    HANDLE file = CreateFileW(
        path.c_str(),
        GENERIC_WRITE,
        FILE_SHARE_READ,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (file != INVALID_HANDLE_VALUE)
    {
        DWORD written = 0;
        const wchar_t bom = 0xFEFF;
        WriteFile(file, &bom, sizeof(bom), &written, nullptr);
        if (!message.empty())
        {
            WriteFile(
                file,
                message.c_str(),
                static_cast<DWORD>(message.size() * sizeof(wchar_t)),
                &written,
                nullptr);
        }
        CloseHandle(file);
    }
    ExitProcess(5);
}

template <typename T>
class ComPtr
{
public:
    ComPtr() = default;
    ~ComPtr()
    {
        Reset();
    }

    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    ComPtr(ComPtr&& other) noexcept : value_(other.value_)
    {
        other.value_ = nullptr;
    }

    ComPtr& operator=(ComPtr&& other) noexcept
    {
        if (this != &other)
        {
            Reset();
            value_ = other.value_;
            other.value_ = nullptr;
        }
        return *this;
    }

    T* Get() const
    {
        return value_;
    }

    T* operator->() const
    {
        return value_;
    }

    explicit operator bool() const
    {
        return value_ != nullptr;
    }

    T** Put()
    {
        Reset();
        return &value_;
    }

    void CopyFrom(T* value)
    {
        Reset();
        value_ = value;
        if (value_)
        {
            value_->AddRef();
        }
    }

    void Reset()
    {
        if (value_)
        {
            value_->Release();
            value_ = nullptr;
        }
    }

private:
    T* value_ = nullptr;
};

class EnvironmentCompletedHandler final
    : public ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler
{
public:
    using Callback = std::function<HRESULT(HRESULT, ICoreWebView2Environment*)>;

    explicit EnvironmentCompletedHandler(Callback callback) : callback_(std::move(callback))
    {
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override
    {
        if (!object)
        {
            return E_POINTER;
        }
        if (IsEqualIID(iid, IID_IUnknown) ||
            IsEqualIID(iid, IID_ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler))
        {
            *object = static_cast<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*>(this);
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return static_cast<ULONG>(InterlockedIncrement(&references_));
    }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const auto references = static_cast<ULONG>(InterlockedDecrement(&references_));
        if (references == 0)
        {
            delete this;
        }
        return references;
    }

    HRESULT STDMETHODCALLTYPE Invoke(
        HRESULT result,
        ICoreWebView2Environment* environment) override
    {
        return callback_(result, environment);
    }

private:
    ~EnvironmentCompletedHandler() = default;

    LONG references_ = 1;
    Callback callback_;
};

class ControllerCompletedHandler final
    : public ICoreWebView2CreateCoreWebView2ControllerCompletedHandler
{
public:
    using Callback = std::function<HRESULT(HRESULT, ICoreWebView2Controller*)>;

    explicit ControllerCompletedHandler(Callback callback) : callback_(std::move(callback))
    {
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override
    {
        if (!object)
        {
            return E_POINTER;
        }
        if (IsEqualIID(iid, IID_IUnknown) ||
            IsEqualIID(iid, IID_ICoreWebView2CreateCoreWebView2ControllerCompletedHandler))
        {
            *object = static_cast<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler*>(this);
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return static_cast<ULONG>(InterlockedIncrement(&references_));
    }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const auto references = static_cast<ULONG>(InterlockedDecrement(&references_));
        if (references == 0)
        {
            delete this;
        }
        return references;
    }

    HRESULT STDMETHODCALLTYPE Invoke(
        HRESULT result,
        ICoreWebView2Controller* controller) override
    {
        return callback_(result, controller);
    }

private:
    ~ControllerCompletedHandler() = default;

    LONG references_ = 1;
    Callback callback_;
};

class ScriptCompletedHandler final
    : public ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler
{
public:
    using Callback = std::function<HRESULT(HRESULT)>;

    explicit ScriptCompletedHandler(Callback callback) : callback_(std::move(callback))
    {
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override
    {
        if (!object)
        {
            return E_POINTER;
        }
        if (IsEqualIID(iid, IID_IUnknown) ||
            IsEqualIID(iid, IID_ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler))
        {
            *object =
                static_cast<ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler*>(this);
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return static_cast<ULONG>(InterlockedIncrement(&references_));
    }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const auto references = static_cast<ULONG>(InterlockedDecrement(&references_));
        if (references == 0)
        {
            delete this;
        }
        return references;
    }

    HRESULT STDMETHODCALLTYPE Invoke(HRESULT result, LPCWSTR) override
    {
        return callback_(result);
    }

private:
    ~ScriptCompletedHandler() = default;

    LONG references_ = 1;
    Callback callback_;
};

class WebMessageHandler final : public ICoreWebView2WebMessageReceivedEventHandler
{
public:
    using Callback =
        std::function<HRESULT(ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs*)>;

    explicit WebMessageHandler(Callback callback) : callback_(std::move(callback))
    {
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override
    {
        if (!object)
        {
            return E_POINTER;
        }
        if (IsEqualIID(iid, IID_IUnknown) ||
            IsEqualIID(iid, IID_ICoreWebView2WebMessageReceivedEventHandler))
        {
            *object = static_cast<ICoreWebView2WebMessageReceivedEventHandler*>(this);
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return static_cast<ULONG>(InterlockedIncrement(&references_));
    }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const auto references = static_cast<ULONG>(InterlockedDecrement(&references_));
        if (references == 0)
        {
            delete this;
        }
        return references;
    }

    HRESULT STDMETHODCALLTYPE Invoke(
        ICoreWebView2* sender,
        ICoreWebView2WebMessageReceivedEventArgs* arguments) override
    {
        return callback_(sender, arguments);
    }

private:
    ~WebMessageHandler() = default;

    LONG references_ = 1;
    Callback callback_;
};

class WebResourceRequestedHandler final
    : public ICoreWebView2WebResourceRequestedEventHandler
{
public:
    using Callback =
        std::function<HRESULT(ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs*)>;

    explicit WebResourceRequestedHandler(Callback callback)
        : callback_(std::move(callback))
    {
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override
    {
        if (!object)
        {
            return E_POINTER;
        }
        if (IsEqualIID(iid, IID_IUnknown) ||
            IsEqualIID(iid, IID_ICoreWebView2WebResourceRequestedEventHandler))
        {
            *object =
                static_cast<ICoreWebView2WebResourceRequestedEventHandler*>(this);
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return static_cast<ULONG>(InterlockedIncrement(&references_));
    }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const auto references =
            static_cast<ULONG>(InterlockedDecrement(&references_));
        if (references == 0)
        {
            delete this;
        }
        return references;
    }

    HRESULT STDMETHODCALLTYPE Invoke(
        ICoreWebView2* sender,
        ICoreWebView2WebResourceRequestedEventArgs* arguments) override
    {
        return callback_(sender, arguments);
    }

private:
    ~WebResourceRequestedHandler() = default;

    LONG references_ = 1;
    Callback callback_;
};

class PrintCompletedHandler final : public ICoreWebView2PrintToPdfCompletedHandler
{
public:
    using Callback = std::function<HRESULT(HRESULT, BOOL)>;

    explicit PrintCompletedHandler(Callback callback) : callback_(std::move(callback))
    {
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override
    {
        if (!object)
        {
            return E_POINTER;
        }
        if (IsEqualIID(iid, IID_IUnknown) ||
            IsEqualIID(iid, IID_ICoreWebView2PrintToPdfCompletedHandler))
        {
            *object = static_cast<ICoreWebView2PrintToPdfCompletedHandler*>(this);
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return static_cast<ULONG>(InterlockedIncrement(&references_));
    }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const auto references = static_cast<ULONG>(InterlockedDecrement(&references_));
        if (references == 0)
        {
            delete this;
        }
        return references;
    }

    HRESULT STDMETHODCALLTYPE Invoke(HRESULT result, BOOL printed) override
    {
        return callback_(result, printed);
    }

private:
    ~PrintCompletedHandler() = default;

    LONG references_ = 1;
    Callback callback_;
};

std::vector<std::uint8_t> LoadBinaryResource(int identifier)
{
    const HRSRC resource = FindResourceW(
        nullptr,
        MAKEINTRESOURCEW(identifier),
        RT_RCDATA);
    if (!resource)
    {
        return {};
    }

    const DWORD size = SizeofResource(nullptr, resource);
    const HGLOBAL loaded = LoadResource(nullptr, resource);
    const void* bytes = loaded ? LockResource(loaded) : nullptr;
    if (!bytes || size == 0)
    {
        return {};
    }

    const auto* first = static_cast<const std::uint8_t*>(bytes);
    return {first, first + size};
}

std::string LoadTextResource(int identifier)
{
    const auto bytes = LoadBinaryResource(identifier);
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

std::wstring Utf8ToWide(std::string_view input)
{
    if (input.empty())
    {
        return {};
    }

    const int size = MultiByteToWideChar(
        CP_UTF8,
        0,
        input.data(),
        static_cast<int>(input.size()),
        nullptr,
        0);
    if (size <= 0)
    {
        return {};
    }

    std::wstring output(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(
        CP_UTF8,
        0,
        input.data(),
        static_cast<int>(input.size()),
        output.data(),
        size);
    return output;
}

std::string WideToUtf8(std::wstring_view input)
{
    if (input.empty())
    {
        return {};
    }

    const int size = WideCharToMultiByte(
        CP_UTF8,
        0,
        input.data(),
        static_cast<int>(input.size()),
        nullptr,
        0,
        nullptr,
        nullptr);
    if (size <= 0)
    {
        return {};
    }

    std::string output(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(
        CP_UTF8,
        0,
        input.data(),
        static_cast<int>(input.size()),
        output.data(),
        size,
        nullptr,
        nullptr);
    return output;
}

std::string Base64Encode(std::string_view input)
{
    static constexpr char alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

    std::string output;
    output.reserve(((input.size() + 2) / 3) * 4);
    for (std::size_t offset = 0; offset < input.size(); offset += 3)
    {
        const auto first = static_cast<unsigned char>(input[offset]);
        const auto second = offset + 1 < input.size()
            ? static_cast<unsigned char>(input[offset + 1])
            : 0;
        const auto third = offset + 2 < input.size()
            ? static_cast<unsigned char>(input[offset + 2])
            : 0;

        const std::uint32_t block =
            (static_cast<std::uint32_t>(first) << 16) |
            (static_cast<std::uint32_t>(second) << 8) |
            static_cast<std::uint32_t>(third);

        output.push_back(alphabet[(block >> 18) & 0x3F]);
        output.push_back(alphabet[(block >> 12) & 0x3F]);
        output.push_back(offset + 1 < input.size() ? alphabet[(block >> 6) & 0x3F] : '=');
        output.push_back(offset + 2 < input.size() ? alphabet[block & 0x3F] : '=');
    }
    return output;
}

bool ReplaceToken(
    std::string& text,
    std::string_view token,
    std::string_view replacement)
{
    const std::size_t position = text.find(token);
    if (position == std::string::npos)
    {
        return false;
    }

    text.replace(position, token.size(), replacement);
    return true;
}

std::wstring FormatError(HRESULT result)
{
    std::wostringstream stream;
    stream << L"0x" << std::hex << std::uppercase
           << static_cast<unsigned long>(result);
    return stream.str();
}

std::wstring GetLocalAppDataDirectory()
{
    DWORD size = GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
    if (size == 0)
    {
        return {};
    }
    std::wstring path(size - 1, L'\0');
    GetEnvironmentVariableW(L"LOCALAPPDATA", path.data(), size);
    return path;
}

bool WriteResourceFile(const std::filesystem::path& path, int resourceIdentifier)
{
    const auto bytes = LoadBinaryResource(resourceIdentifier);
    if (bytes.empty())
    {
        return false;
    }

    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error)
    {
        return false;
    }

    if (std::filesystem::exists(path, error) &&
        std::filesystem::file_size(path, error) == bytes.size())
    {
        return true;
    }

    const auto temporaryPath = path.wstring() + L".tmp";
    {
        std::ofstream output(
            std::filesystem::path(temporaryPath),
            std::ios::binary | std::ios::trunc);
        if (!output)
        {
            return false;
        }
        output.write(
            reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
        if (!output)
        {
            return false;
        }
    }

    if (!MoveFileExW(
            temporaryPath.c_str(),
            path.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        DeleteFileW(temporaryPath.c_str());
        return false;
    }
    return true;
}

bool IsValidUtf8(const std::string& input)
{
    if (input.empty())
    {
        return true;
    }
    return MultiByteToWideChar(
               CP_UTF8,
               MB_ERR_INVALID_CHARS,
               input.data(),
               static_cast<int>(input.size()),
               nullptr,
               0) > 0;
}

std::string NormalizeDocumentBytes(std::string input)
{
    if (input.size() >= 3 &&
        static_cast<unsigned char>(input[0]) == 0xEF &&
        static_cast<unsigned char>(input[1]) == 0xBB &&
        static_cast<unsigned char>(input[2]) == 0xBF)
    {
        input.erase(0, 3);
        return input;
    }

    if (input.size() >= 2 &&
        static_cast<unsigned char>(input[0]) == 0xFF &&
        static_cast<unsigned char>(input[1]) == 0xFE)
    {
        const std::size_t characterCount = (input.size() - 2) / sizeof(wchar_t);
        const auto* text = reinterpret_cast<const wchar_t*>(input.data() + 2);
        return WideToUtf8(std::wstring_view(text, characterCount));
    }

    if (IsValidUtf8(input))
    {
        return input;
    }

    const int wideSize = MultiByteToWideChar(
        CP_ACP,
        0,
        input.data(),
        static_cast<int>(input.size()),
        nullptr,
        0);
    if (wideSize <= 0)
    {
        return input;
    }

    std::wstring wide(static_cast<std::size_t>(wideSize), L'\0');
    MultiByteToWideChar(
        CP_ACP,
        0,
        input.data(),
        static_cast<int>(input.size()),
        wide.data(),
        wideSize);
    return WideToUtf8(wide);
}

std::string ReadDocument(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
    {
        return {};
    }
    std::ostringstream output;
    output << input.rdbuf();
    return NormalizeDocumentBytes(output.str());
}

std::wstring JsonStringValue(const std::wstring& json, std::wstring_view key)
{
    const std::wstring marker = L"\"" + std::wstring(key) + L"\"";
    std::size_t position = json.find(marker);
    if (position == std::wstring::npos)
    {
        return {};
    }
    position = json.find(L':', position + marker.size());
    if (position == std::wstring::npos)
    {
        return {};
    }
    position = json.find(L'"', position + 1);
    if (position == std::wstring::npos)
    {
        return {};
    }

    std::wstring value;
    bool escaped = false;
    for (++position; position < json.size(); ++position)
    {
        const wchar_t character = json[position];
        if (escaped)
        {
            switch (character)
            {
            case L'"':
            case L'\\':
            case L'/':
                value.push_back(character);
                break;
            case L'b':
                value.push_back(L'\b');
                break;
            case L'f':
                value.push_back(L'\f');
                break;
            case L'n':
                value.push_back(L'\n');
                break;
            case L'r':
                value.push_back(L'\r');
                break;
            case L't':
                value.push_back(L'\t');
                break;
            default:
                value.push_back(character);
                break;
            }
            escaped = false;
        }
        else if (character == L'\\')
        {
            escaped = true;
        }
        else if (character == L'"')
        {
            break;
        }
        else
        {
            value.push_back(character);
        }
    }
    return value;
}

bool JsonBooleanValue(const std::wstring& json, std::wstring_view key)
{
    const std::wstring marker = L"\"" + std::wstring(key) + L"\"";
    const std::size_t keyPosition = json.find(marker);
    if (keyPosition == std::wstring::npos)
    {
        return false;
    }
    const std::size_t colonPosition = json.find(L':', keyPosition + marker.size());
    if (colonPosition == std::wstring::npos)
    {
        return false;
    }
    const std::size_t valuePosition = json.find_first_not_of(L" \t\r\n", colonPosition + 1);
    return valuePosition != std::wstring::npos &&
           json.compare(valuePosition, 4, L"true") == 0;
}

bool IsMarkdownPath(const std::filesystem::path& path)
{
    std::wstring extension = path.extension().wstring();
    std::transform(
        extension.begin(),
        extension.end(),
        extension.begin(),
        towlower);
    return extension == L".md" ||
        extension == L".markdown" ||
        extension == L".txt";
}

bool HasFileDrop(IDataObject* dataObject)
{
    if (!dataObject)
    {
        return false;
    }
    FORMATETC format{};
    format.cfFormat = CF_HDROP;
    format.dwAspect = DVASPECT_CONTENT;
    format.lindex = -1;
    format.tymed = TYMED_HGLOBAL;
    return SUCCEEDED(dataObject->QueryGetData(&format));
}

std::wstring PathFromAdditionalObjects(
    ICoreWebView2WebMessageReceivedEventArgs* arguments)
{
    if (!arguments)
    {
        return {};
    }

    ComPtr<ICoreWebView2WebMessageReceivedEventArgs2> arguments2;
    if (FAILED(arguments->QueryInterface(
            IID_ICoreWebView2WebMessageReceivedEventArgs2,
            reinterpret_cast<void**>(arguments2.Put()))) ||
        !arguments2)
    {
        return {};
    }

    ComPtr<ICoreWebView2ObjectCollectionView> objects;
    if (FAILED(arguments2->get_AdditionalObjects(objects.Put())) || !objects)
    {
        return {};
    }

    UINT32 count = 0;
    if (FAILED(objects->get_Count(&count)) || count == 0)
    {
        return {};
    }

    for (UINT32 index = 0; index < count; ++index)
    {
        ComPtr<IUnknown> object;
        if (FAILED(objects->GetValueAtIndex(index, object.Put())) || !object)
        {
            continue;
        }

        ComPtr<ICoreWebView2File> file;
        if (FAILED(object->QueryInterface(
                IID_ICoreWebView2File,
                reinterpret_cast<void**>(file.Put()))) ||
            !file)
        {
            continue;
        }

        LPWSTR rawPath = nullptr;
        if (FAILED(file->get_Path(&rawPath)) || !rawPath)
        {
            continue;
        }
        std::wstring path(rawPath);
        CoTaskMemFree(rawPath);
        if (!path.empty() && IsMarkdownPath(path))
        {
            return path;
        }
    }
    return {};
}

class NativeApplication;

// CLI-03/05：单次转换的结果记录。status 供 --json 与汇总使用。
enum class CliStatus
{
    Success,
    Partial, // PDF 已写出但有内容未渲染
    Failed
};

struct CliResult
{
    std::wstring input;
    std::wstring output;
    CliStatus status = CliStatus::Failed;
    int code = 0;
    std::wstring message;
    int failedImages = 0;
    int failedFormulas = 0;
    int failedDiagrams = 0;
    std::uintmax_t bytes = 0;
    unsigned long long elapsedMs = 0;
    std::size_t order = 0; // 命令行输入顺序，汇总时按它排列
};

class FileDropTarget final : public IDropTarget
{
public:
    explicit FileDropTarget(NativeApplication* application) : application_(application)
    {
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override;
    ULONG STDMETHODCALLTYPE AddRef() override;
    ULONG STDMETHODCALLTYPE Release() override;
    HRESULT STDMETHODCALLTYPE DragEnter(
        IDataObject* dataObject,
        DWORD keyState,
        POINTL point,
        DWORD* effect) override;
    HRESULT STDMETHODCALLTYPE DragOver(
        DWORD keyState,
        POINTL point,
        DWORD* effect) override;
    HRESULT STDMETHODCALLTYPE DragLeave() override;
    HRESULT STDMETHODCALLTYPE Drop(
        IDataObject* dataObject,
        DWORD keyState,
        POINTL point,
        DWORD* effect) override;

private:
    ~FileDropTarget() = default;

    LONG references_ = 1;
    bool acceptsDrop_ = false;
    NativeApplication* application_ = nullptr;
};

int JsonIntegerValue(const std::wstring& json, std::wstring_view key)
{
    const std::wstring marker = L"\"" + std::wstring(key) + L"\"";
    const std::size_t keyPosition = json.find(marker);
    if (keyPosition == std::wstring::npos)
    {
        return 0;
    }
    const std::size_t colonPosition = json.find(L':', keyPosition + marker.size());
    if (colonPosition == std::wstring::npos)
    {
        return 0;
    }
    const std::size_t valuePosition = json.find_first_of(L"-0123456789", colonPosition + 1);
    if (valuePosition == std::wstring::npos)
    {
        return 0;
    }
    return static_cast<int>(wcstol(json.c_str() + valuePosition, nullptr, 10));
}

class NativeApplication
{
public:
    explicit NativeApplication(HINSTANCE instance)
        : instance_(instance)
    {
    }

    ~NativeApplication()
    {
        ShutdownFileDrop();
        webView_.Reset();
        controller_.Reset();
        environment_.Reset();
        if (loaderModule_)
        {
            FreeLibrary(loaderModule_);
        }
    }

    // CLI-02：带路径启动时，页面 ready 后自动打开该文稿。
    void SetPendingOpenPath(const std::wstring& path)
    {
        pendingOpenPath_ = path;
    }

    // 路径不可用时仍打开界面，ready 后提示，不静默失败。
    void SetPendingOpenError(const std::wstring& message)
    {
        pendingOpenError_ = message;
    }

    // CLI-03：进入无界面转换模式。调用方需在 CreateMainWindow 之前完成
    // 预检并给出 (输入顺序, 绝对化输入) 列表；全部输入预检失败时列表为空，
    // 直接输出汇总退出，不创建 WebView。
    void StartCli(
        const inkstone::CliOptions& options,
        std::vector<std::pair<std::size_t, std::filesystem::path>> inputs,
        std::vector<CliResult> preflightFailures)
    {
        cliMode_ = true;
        cliOptions_ = options;
        cliQueue_ = std::move(inputs);
        cliResults_ = std::move(preflightFailures);
        cliRunStart_ = GetTickCount64();
    }

    const std::vector<CliResult>& CliResults() const
    {
        return cliResults_;
    }

    // 预检全部失败时使用：不创建窗口，直接输出汇总并给出退出码。
    int ReportCliFailures()
    {
        if (cliOptions_.json)
        {
            PrintCliJson();
        }
        else if (!cliOptions_.quiet)
        {
            PrintCliSummary();
        }
        else
        {
            PrintCliFailuresOnly();
        }
        return FirstCliFailureCode();
    }

    const inkstone::CliOptions& CliOptions() const
    {
        return cliOptions_;
    }

    bool CreateMainWindow()
    {
        WNDCLASSEXW windowClass{};
        windowClass.cbSize = sizeof(windowClass);
        windowClass.style = CS_HREDRAW | CS_VREDRAW;
        windowClass.lpfnWndProc = WindowProcedure;
        windowClass.hInstance = instance_;
        windowClass.hIcon = static_cast<HICON>(LoadImageW(
            instance_,
            MAKEINTRESOURCEW(IDI_INKSTONE_PDF),
            IMAGE_ICON,
            GetSystemMetrics(SM_CXICON),
            GetSystemMetrics(SM_CYICON),
            LR_DEFAULTCOLOR | LR_SHARED));
        windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        windowClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        windowClass.lpszClassName = kWindowClassName;
        windowClass.hIconSm = static_cast<HICON>(LoadImageW(
            instance_,
            MAKEINTRESOURCEW(IDI_INKSTONE_PDF),
            IMAGE_ICON,
            GetSystemMetrics(SM_CXSMICON),
            GetSystemMetrics(SM_CYSMICON),
            LR_DEFAULTCOLOR | LR_SHARED));

        if (!RegisterClassExW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        {
            return false;
        }

        if (cliMode_)
        {
            // CLI-03：从不显示的 POPUP 窗口，不注册拖放，不设图标。
            // 固定 1280×900 视口，保证隐藏状态下布局测量非零
            // （Mermaid 的 getBBox 依赖真实布局）。
            window_ = CreateWindowExW(
                WS_EX_NOACTIVATE,
                kWindowClassName,
                kWindowTitle,
                WS_POPUP,
                0,
                0,
                1280,
                900,
                nullptr,
                nullptr,
                instance_,
                this);
            if (!window_)
            {
                return false;
            }
            return InitializeWebView();
        }

        RECT windowRectangle{0, 0, 1360, 860};
        AdjustWindowRectEx(
            &windowRectangle,
            WS_OVERLAPPEDWINDOW,
            FALSE,
            WS_EX_APPWINDOW);

        const int width = windowRectangle.right - windowRectangle.left;
        const int height = windowRectangle.bottom - windowRectangle.top;
        const int x = (GetSystemMetrics(SM_CXSCREEN) - width) / 2;
        const int y = (GetSystemMetrics(SM_CYSCREEN) - height) / 2;

        window_ = CreateWindowExW(
            WS_EX_APPWINDOW,
            kWindowClassName,
            kWindowTitle,
            WS_OVERLAPPEDWINDOW,
            std::max(0, x),
            std::max(0, y),
            width,
            height,
            nullptr,
            nullptr,
            instance_,
            this);
        if (!window_)
        {
            return false;
        }

        SendMessageW(window_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(windowClass.hIcon));
        SendMessageW(window_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(windowClass.hIconSm));
        DragAcceptFiles(window_, TRUE);
        ShowWindow(window_, SW_SHOW);
        UpdateWindow(window_);
        return InitializeWebView();
    }

    int Run()
    {
        MSG message{};
        while (GetMessageW(&message, nullptr, 0, 0) > 0)
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        return static_cast<int>(message.wParam);
    }

private:
    friend class FileDropTarget;

    using CreateEnvironmentFunction = HRESULT(STDAPICALLTYPE*)(
        PCWSTR,
        PCWSTR,
        ICoreWebView2EnvironmentOptions*,
        ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*);

    static LRESULT CALLBACK WindowProcedure(
        HWND window,
        UINT message,
        WPARAM wParam,
        LPARAM lParam)
    {
        NativeApplication* application =
            reinterpret_cast<NativeApplication*>(GetWindowLongPtrW(window, GWLP_USERDATA));

        if (message == WM_NCCREATE)
        {
            const auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
            application = static_cast<NativeApplication*>(create->lpCreateParams);
            SetWindowLongPtrW(
                window,
                GWLP_USERDATA,
                reinterpret_cast<LONG_PTR>(application));
        }

        if (!application)
        {
            return DefWindowProcW(window, message, wParam, lParam);
        }

        switch (message)
        {
        case WM_SIZE:
            application->ResizeWebView();
            application->AttachFileDropWindows();
            return 0;
        case WM_DROPFILES:
            application->HandleWmDropFiles(reinterpret_cast<HDROP>(wParam));
            return 0;
        case WM_GETMINMAXINFO:
        {
            auto* information = reinterpret_cast<MINMAXINFO*>(lParam);
            information->ptMinTrackSize.x = 980;
            information->ptMinTrackSize.y = 680;
            return 0;
        }
        case WM_DPICHANGED:
        {
            const auto* rectangle = reinterpret_cast<RECT*>(lParam);
            SetWindowPos(
                window,
                nullptr,
                rectangle->left,
                rectangle->top,
                rectangle->right - rectangle->left,
                rectangle->bottom - rectangle->top,
                SWP_NOACTIVATE | SWP_NOZORDER);
            return 0;
        }
        case WM_TIMER:
            if (wParam == kCliWatchdogTimerId)
            {
                application->OnCliWatchdog();
                return 0;
            }
            break;
        case WM_DESTROY:
            application->ShutdownFileDrop();
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(window, message, wParam, lParam);
        }
    }

    bool InitializeWebView()
    {
        const std::wstring localAppData = GetLocalAppDataDirectory();
        if (localAppData.empty())
        {
            ShowStartupError(L"无法确定本机应用数据目录。");
            return false;
        }

        const std::filesystem::path runtimeDirectory =
            std::filesystem::path(localAppData) /
            L"InkstonePdf" /
            L"Runtime" /
            kWebView2Version;
        const std::filesystem::path loaderPath =
            runtimeDirectory / L"WebView2Loader.dll";

        if (!WriteResourceFile(loaderPath, IDR_WEBVIEW2_LOADER))
        {
            ShowStartupError(L"无法准备 WebView2 原生加载器。");
            return false;
        }

        loaderModule_ = LoadLibraryW(loaderPath.c_str());
        if (!loaderModule_)
        {
            ShowStartupError(L"无法加载 WebView2 原生加载器。");
            return false;
        }

        const auto createEnvironment = reinterpret_cast<CreateEnvironmentFunction>(
            GetProcAddress(loaderModule_, "CreateCoreWebView2EnvironmentWithOptions"));
        if (!createEnvironment)
        {
            ShowStartupError(L"WebView2 原生加载器缺少初始化入口。");
            return false;
        }

        const std::filesystem::path userDataDirectory =
            std::filesystem::path(localAppData) /
            L"InkstonePdf" /
            (cliMode_ ? L"WebView2-Cli" : L"WebView2");
        std::error_code directoryError;
        std::filesystem::create_directories(userDataDirectory, directoryError);

        if (cliMode_)
        {
            // 与界面分开的用户数据目录：界面开着时跑 CLI 不会因浏览器参数
            // 不一致而创建失败（F11）。多个 CLI 进程参数相同，可共用。
            // 三层参数是隐藏窗口下渲染节流的保险（阶段 0 实测当前
            // Runtime 不休眠 rAF，保留以防其他环境回退）。
            SetEnvironmentVariableW(
                L"WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS",
                L"--disable-background-timer-throttling "
                L"--disable-renderer-backgrounding "
                L"--disable-backgrounding-occluded-windows");
        }

        auto* handler = new EnvironmentCompletedHandler(
            [this](HRESULT result, ICoreWebView2Environment* environment) {
                return OnEnvironmentCreated(result, environment);
            });
        const HRESULT result = createEnvironment(
            nullptr,
            userDataDirectory.c_str(),
            nullptr,
            handler);
        handler->Release();

        if (FAILED(result))
        {
            ShowStartupError(
                L"无法启动 Microsoft Edge WebView2 Runtime。\n\n错误：" +
                FormatError(result));
            return false;
        }
        return true;
    }

    HRESULT OnEnvironmentCreated(
        HRESULT result,
        ICoreWebView2Environment* environment)
    {
        if (FAILED(result) || !environment)
        {
            ShowStartupError(
                L"没有检测到可用的 Microsoft Edge WebView2 Runtime。\n"
                L"请安装 WebView2 Runtime 后重新启动。\n\n错误：" +
                FormatError(result));
            return result;
        }

        environment_.CopyFrom(environment);
        auto* handler = new ControllerCompletedHandler(
            [this](HRESULT controllerResult, ICoreWebView2Controller* controller) {
                return OnControllerCreated(controllerResult, controller);
            });
        const HRESULT createResult =
            environment_->CreateCoreWebView2Controller(window_, handler);
        handler->Release();
        return createResult;
    }

    HRESULT OnControllerCreated(
        HRESULT result,
        ICoreWebView2Controller* controller)
    {
        if (FAILED(result) || !controller)
        {
            ShowStartupError(
                L"WebView2 窗口初始化失败。\n\n错误：" +
                FormatError(result));
            return result;
        }

        controller_.CopyFrom(controller);
        HRESULT coreResult = controller_->get_CoreWebView2(webView_.Put());
        if (FAILED(coreResult) || !webView_)
        {
            ShowStartupError(
                L"无法取得 WebView2 核心接口。\n\n错误：" +
                FormatError(coreResult));
            return coreResult;
        }

        ResizeWebView();
        controller_->put_IsVisible(TRUE);
        controller_->QueryInterface(
            IID_ICoreWebView2Controller4,
            reinterpret_cast<void**>(controller4_.Put()));

        ComPtr<ICoreWebView2Settings> settings;
        if (SUCCEEDED(webView_->get_Settings(settings.Put())) && settings)
        {
            settings->put_AreDevToolsEnabled(FALSE);
            settings->put_AreDefaultContextMenusEnabled(FALSE);
            settings->put_IsStatusBarEnabled(FALSE);
        }

        auto* messageHandler = new WebMessageHandler(
            [this](
                ICoreWebView2* sender,
                ICoreWebView2WebMessageReceivedEventArgs* arguments) {
                return OnWebMessage(sender, arguments);
            });
        const HRESULT eventResult =
            webView_->add_WebMessageReceived(messageHandler, &messageToken_);
        messageHandler->Release();
        if (FAILED(eventResult))
        {
            return eventResult;
        }

        const HRESULT filterResult = webView_->AddWebResourceRequestedFilter(
            L"https://md-assets.local/*",
            COREWEBVIEW2_WEB_RESOURCE_CONTEXT_IMAGE);
        if (FAILED(filterResult))
        {
            return filterResult;
        }

        auto* resourceHandler = new WebResourceRequestedHandler(
            [this](
                ICoreWebView2* sender,
                ICoreWebView2WebResourceRequestedEventArgs* arguments) {
                return OnWebResourceRequested(sender, arguments);
            });
        const HRESULT resourceEventResult =
            webView_->add_WebResourceRequested(
                resourceHandler,
                &resourceRequestToken_);
        resourceHandler->Release();
        if (FAILED(resourceEventResult))
        {
            return resourceEventResult;
        }

        InstallFileDrop();

        // KaTeX 不在此处注入：它在加载时检查 document.compatMode，
        // DocumentCreated 脚本早于 DOCTYPE 解析，会误判 quirks 并禁用 render。
        // KaTeX 改为随页面占位符 __INKSTONE_KATEX_JS__ 在 NavigateToString 后加载。
        const std::string script =
            LoadTextResource(IDR_MARKED_JS) +
            "\n//# sourceURL=inkstone-marked.js\n" +
            LoadTextResource(IDR_DOMPURIFY_JS) +
            "\n//# sourceURL=inkstone-dompurify.js\n" +
            LoadTextResource(IDR_MERMAID_JS) +
            "\n//# sourceURL=inkstone-mermaid.js\n";
        const std::wstring wideScript = Utf8ToWide(script);
        if (wideScript.empty())
        {
            ShowStartupError(L"无法载入内嵌 Markdown 渲染组件。");
            return E_FAIL;
        }

        auto* scriptHandler = new ScriptCompletedHandler(
            [this](HRESULT scriptResult) {
                if (FAILED(scriptResult))
                {
                    ShowStartupError(
                        L"无法注册 Markdown 渲染组件。\n\n错误：" +
                        FormatError(scriptResult));
                    return scriptResult;
                }

                std::string pageSource = LoadTextResource(IDR_WEB_UI);
                if (pageSource.empty())
                {
                    ShowStartupError(L"无法载入内嵌应用界面。");
                    return E_FAIL;
                }

                const auto brandLogo = LoadBinaryResource(IDR_BRAND_LOGO);
                if (brandLogo.empty())
                {
                    ShowStartupError(L"无法载入内嵌品牌图标。");
                    return E_FAIL;
                }

                const std::string brandLogoData =
                    "data:image/png;base64," +
                    Base64Encode(std::string_view(
                        reinterpret_cast<const char*>(brandLogo.data()),
                        brandLogo.size()));
                if (!ReplaceToken(
                        pageSource,
                        "__INKSTONE_BRAND_LOGO__",
                        brandLogoData))
                {
                    ShowStartupError(L"应用界面缺少品牌图标占位符。");
                    return E_FAIL;
                }

                const std::string katexStyles = LoadTextResource(IDR_KATEX_CSS);
                if (!ReplaceToken(
                        pageSource,
                        "__INKSTONE_KATEX_CSS__",
                        katexStyles))
                {
                    ShowStartupError(L"应用界面缺少数学公式样式占位符。");
                    return E_FAIL;
                }

                const std::string katexScript = LoadTextResource(IDR_KATEX_JS);
                if (katexScript.empty())
                {
                    ShowStartupError(L"无法载入内嵌数学公式组件。");
                    return E_FAIL;
                }
                if (!ReplaceToken(
                        pageSource,
                        "__INKSTONE_KATEX_JS__",
                        katexScript))
                {
                    ShowStartupError(L"应用界面缺少数学公式脚本占位符。");
                    return E_FAIL;
                }

                const std::wstring page = Utf8ToWide(pageSource);
                if (page.empty())
                {
                    ShowStartupError(L"无法载入内嵌应用界面。");
                    return E_FAIL;
                }
                AttachFileDropWindows();
                return webView_->NavigateToString(page.c_str());
            });
        const HRESULT scriptResult =
            webView_->AddScriptToExecuteOnDocumentCreated(
                wideScript.c_str(),
                scriptHandler);
        scriptHandler->Release();
        return scriptResult;
    }

    HRESULT OnWebMessage(
        ICoreWebView2*,
        ICoreWebView2WebMessageReceivedEventArgs* arguments)
    {
        LPWSTR rawMessage = nullptr;
        const HRESULT result = arguments->get_WebMessageAsJson(&rawMessage);
        if (FAILED(result) || !rawMessage)
        {
            return result;
        }

        const std::wstring message(rawMessage);
        CoTaskMemFree(rawMessage);
        const std::wstring type = JsonStringValue(message, L"type");

        if (cliMode_)
        {
            // CLI-03：只处理 ready / export-pdf / export-failed。
            // select-file、open-dropped-file、reveal-export、
            // set-document-name 一律忽略（4.6）。
            if (type == L"ready")
            {
                pageReady_ = true;
                PostString(L"host-ready|cli");
                StartNextCliTask();
            }
            else if (type == L"export-pdf")
            {
                // jobId 不匹配的回应一律丢弃，防止超时后的迟到消息
                // 污染下一个任务。
                if (JsonIntegerValue(message, L"jobId") == cliJobId_ &&
                    cliTaskActive_)
                {
                    HandleCliExportPdf(message);
                }
            }
            else if (type == L"export-failed")
            {
                if (JsonIntegerValue(message, L"jobId") == cliJobId_ &&
                    cliTaskActive_)
                {
                    FinishCliTask(1, L"页面渲染管线失败");
                }
            }
            return S_OK;
        }

        if (type == L"ready")
        {
            pageReady_ = true;
            PostString(L"host-ready");
            if (!pendingOpenPath_.empty())
            {
                const std::filesystem::path pending(pendingOpenPath_);
                pendingOpenPath_.clear();
                OpenMarkdownDocument(pending);
            }
            else if (!pendingOpenError_.empty())
            {
                PostError(pendingOpenError_);
                pendingOpenError_.clear();
            }
        }
        else if (type == L"select-file")
        {
            SelectMarkdownFile();
        }
        else if (type == L"open-dropped-file")
        {
            const std::wstring path = PathFromAdditionalObjects(arguments);
            if (!path.empty())
            {
                OpenMarkdownDocument(std::filesystem::path(path));
            }
            else
            {
                PostString(L"drop-fallback");
            }
        }
        else if (type == L"reveal-export")
        {
            if (lastExportSucceeded_ && !lastExportPath_.empty())
            {
                RevealInExplorer(lastExportPath_);
            }
        }
        else if (type == L"set-document-name")
        {
            const std::wstring encodedName = JsonStringValue(message, L"nameBase64");
            currentSourceName_ = Utf8ToWide(DecodeBase64Ascii(encodedName));
            if (currentSourceName_.empty())
            {
                currentSourceName_ = L"未命名.md";
            }
            currentSourcePath_.clear();
            ClearAssetMapping();
        }
        else if (type == L"export-pdf")
        {
            ExportPdf(message);
        }

        return S_OK;
    }

    HRESULT OnWebResourceRequested(
        ICoreWebView2*,
        ICoreWebView2WebResourceRequestedEventArgs* arguments)
    {
        if (!arguments || currentAssetDirectory_.empty())
        {
            return S_OK;
        }

        ComPtr<ICoreWebView2WebResourceRequest> request;
        if (FAILED(arguments->get_Request(request.Put())) || !request)
        {
            return S_OK;
        }

        LPWSTR rawUri = nullptr;
        const HRESULT uriResult = request->get_Uri(&rawUri);
        if (FAILED(uriResult) || !rawUri)
        {
            return S_OK;
        }
        const std::wstring uri(rawUri);
        CoTaskMemFree(rawUri);

        constexpr std::wstring_view prefix = L"https://md-assets.local/image?";
        if (uri.size() < prefix.size() ||
            _wcsnicmp(uri.c_str(), prefix.data(), prefix.size()) != 0)
        {
            return S_OK;
        }

        std::wstring_view query(uri);
        query.remove_prefix(prefix.size());
        constexpr std::wstring_view revisionKey = L"revision=";
        constexpr std::wstring_view pathKey = L"path=";
        if (query.starts_with(revisionKey))
        {
            query.remove_prefix(revisionKey.size());
            const auto separator = query.find(L'&');
            if (separator == std::wstring_view::npos ||
                query.substr(0, separator) != assetRevision_)
            {
                return SetImageResponse(arguments, {}, L"text/plain", 404, L"Not Found");
            }
            query.remove_prefix(separator + 1);
        }
        if (query.size() < pathKey.size() ||
            _wcsnicmp(query.data(), pathKey.data(), pathKey.size()) != 0)
        {
            return SetImageResponse(arguments, {}, L"text/plain", 404, L"Not Found");
        }
        query.remove_prefix(pathKey.size());

        const std::wstring decodedSource = DecodePercentEncodedUtf8(query);
        const std::filesystem::path imagePath =
            ResolveLocalImagePath(decodedSource);
        if (imagePath.empty() || !IsSupportedImagePath(imagePath))
        {
            return SetImageResponse(arguments, {}, L"text/plain", 404, L"Not Found");
        }

        std::ifstream input(imagePath, std::ios::binary);
        if (!input)
        {
            return SetImageResponse(arguments, {}, L"text/plain", 404, L"Not Found");
        }
        const std::vector<std::uint8_t> bytes{
            std::istreambuf_iterator<char>(input),
            std::istreambuf_iterator<char>()};
        if (bytes.empty() || bytes.size() > 100 * 1024 * 1024)
        {
            return SetImageResponse(
                arguments,
                {},
                L"text/plain",
                413,
                L"Payload Too Large");
        }

        return SetImageResponse(
            arguments,
            bytes,
            ImageContentType(imagePath),
            200,
            L"OK");
    }

    static std::string DecodeBase64Ascii(std::wstring_view encoded)
    {
        const auto decodeCharacter = [](wchar_t character) -> int {
            if (character >= L'A' && character <= L'Z')
            {
                return character - L'A';
            }
            if (character >= L'a' && character <= L'z')
            {
                return character - L'a' + 26;
            }
            if (character >= L'0' && character <= L'9')
            {
                return character - L'0' + 52;
            }
            if (character == L'+')
            {
                return 62;
            }
            if (character == L'/')
            {
                return 63;
            }
            return -1;
        };

        std::string output;
        std::uint32_t accumulator = 0;
        int bits = 0;
        for (const wchar_t wideCharacter : encoded)
        {
            if (wideCharacter == L'=')
            {
                break;
            }
            const int value = decodeCharacter(wideCharacter);
            if (value < 0)
            {
                continue;
            }
            accumulator =
                (accumulator << 6) | static_cast<std::uint32_t>(value);
            bits += 6;
            if (bits >= 8)
            {
                bits -= 8;
                output.push_back(static_cast<char>((accumulator >> bits) & 0xFF));
            }
        }
        return output;
    }

    static std::wstring DecodePercentEncodedUtf8Once(std::wstring_view encoded)
    {
        const auto hexValue = [](wchar_t character) -> int {
            if (character >= L'0' && character <= L'9')
            {
                return character - L'0';
            }
            if (character >= L'a' && character <= L'f')
            {
                return character - L'a' + 10;
            }
            if (character >= L'A' && character <= L'F')
            {
                return character - L'A' + 10;
            }
            return -1;
        };

        std::string bytes;
        bytes.reserve(encoded.size());
        for (std::size_t index = 0; index < encoded.size(); ++index)
        {
            if (encoded[index] == L'%' && index + 2 < encoded.size())
            {
                const int high = hexValue(encoded[index + 1]);
                const int low = hexValue(encoded[index + 2]);
                if (high >= 0 && low >= 0)
                {
                    bytes.push_back(static_cast<char>((high << 4) | low));
                    index += 2;
                    continue;
                }
            }

            const std::wstring character(1, encoded[index]);
            bytes += WideToUtf8(character);
        }
        return Utf8ToWide(bytes);
    }

    // Chromium 会把 query 里的 % 再编码成 %25，一次解码只能得到 %E5…。
    // 循环解码到稳定，ASCII 路径第一遍即返回原值，不受影响。
    static std::wstring DecodePercentEncodedUtf8(std::wstring_view encoded)
    {
        std::wstring current(encoded);
        for (int pass = 0; pass < 4; ++pass)
        {
            const std::wstring next = DecodePercentEncodedUtf8Once(
                std::wstring_view(current));
            if (next == current)
            {
                break;
            }
            current = next;
        }
        return current;
    }

    std::filesystem::path ResolveLocalImagePath(
        const std::wstring& source) const
    {
        if (source.empty())
        {
            return {};
        }

        std::wstring localSource = source;
        if (_wcsnicmp(localSource.c_str(), L"file:///", 8) == 0)
        {
            localSource.erase(0, 8);
            std::replace(localSource.begin(), localSource.end(), L'/', L'\\');
        }
        else if (_wcsnicmp(localSource.c_str(), L"file://", 7) == 0)
        {
            localSource.erase(0, 7);
            localSource.insert(0, L"\\\\");
            std::replace(localSource.begin(), localSource.end(), L'/', L'\\');
        }

        const std::filesystem::path requested(localSource);
        const std::filesystem::path candidate = requested.is_absolute()
            ? requested
            : std::filesystem::path(currentAssetDirectory_) / requested;

        std::error_code error;
        const std::filesystem::path normalized =
            std::filesystem::weakly_canonical(candidate, error);
        if (error ||
            !std::filesystem::is_regular_file(normalized, error) ||
            error)
        {
            return {};
        }
        return normalized;
    }

    static bool IsSupportedImagePath(const std::filesystem::path& path)
    {
        std::wstring extension = path.extension().wstring();
        std::transform(
            extension.begin(),
            extension.end(),
            extension.begin(),
            towlower);
        return extension == L".png" ||
            extension == L".jpg" ||
            extension == L".jpeg" ||
            extension == L".gif" ||
            extension == L".webp" ||
            extension == L".bmp" ||
            extension == L".svg" ||
            extension == L".ico" ||
            extension == L".avif";
    }

    static const wchar_t* ImageContentType(const std::filesystem::path& path)
    {
        std::wstring extension = path.extension().wstring();
        std::transform(
            extension.begin(),
            extension.end(),
            extension.begin(),
            towlower);
        if (extension == L".jpg" || extension == L".jpeg")
        {
            return L"image/jpeg";
        }
        if (extension == L".gif")
        {
            return L"image/gif";
        }
        if (extension == L".webp")
        {
            return L"image/webp";
        }
        if (extension == L".bmp")
        {
            return L"image/bmp";
        }
        if (extension == L".svg")
        {
            return L"image/svg+xml";
        }
        if (extension == L".ico")
        {
            return L"image/x-icon";
        }
        if (extension == L".avif")
        {
            return L"image/avif";
        }
        return L"image/png";
    }

    HRESULT SetImageResponse(
        ICoreWebView2WebResourceRequestedEventArgs* arguments,
        const std::vector<std::uint8_t>& bytes,
        const wchar_t* contentType,
        int statusCode,
        const wchar_t* reason)
    {
        const SIZE_T allocationSize =
            std::max<std::size_t>(bytes.size(), 1);
        HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, allocationSize);
        if (!memory)
        {
            return E_OUTOFMEMORY;
        }

        void* destination = GlobalLock(memory);
        if (!destination)
        {
            GlobalFree(memory);
            return E_OUTOFMEMORY;
        }
        if (!bytes.empty())
        {
            std::copy(bytes.begin(), bytes.end(), static_cast<std::uint8_t*>(destination));
        }
        else
        {
            *static_cast<std::uint8_t*>(destination) = 0;
        }
        GlobalUnlock(memory);

        ComPtr<IStream> content;
        const HRESULT streamResult =
            CreateStreamOnHGlobal(memory, TRUE, content.Put());
        if (FAILED(streamResult))
        {
            GlobalFree(memory);
            return streamResult;
        }

        const std::wstring headers =
            L"Content-Type: " + std::wstring(contentType) +
            L"\r\nCache-Control: no-store\r\n";
        ComPtr<ICoreWebView2WebResourceResponse> response;
        const HRESULT responseResult = environment_->CreateWebResourceResponse(
            content.Get(),
            statusCode,
            reason,
            headers.c_str(),
            response.Put());
        if (FAILED(responseResult) || !response)
        {
            return responseResult;
        }
        return arguments->put_Response(response.Get());
    }

    void SelectMarkdownFile()
    {
        std::vector<wchar_t> pathBuffer(32768, L'\0');
        OPENFILENAMEW dialog{};
        dialog.lStructSize = sizeof(dialog);
        dialog.hwndOwner = window_;
        dialog.lpstrFilter =
            L"Markdown 文件 (*.md;*.markdown)\0*.md;*.markdown\0"
            L"文本文件 (*.txt)\0*.txt\0"
            L"所有文件 (*.*)\0*.*\0";
        dialog.lpstrFile = pathBuffer.data();
        dialog.nMaxFile = static_cast<DWORD>(pathBuffer.size());
        dialog.lpstrTitle = L"选择 Markdown 文件";
        dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

        if (!GetOpenFileNameW(&dialog))
        {
            return;
        }

        OpenMarkdownDocument(std::filesystem::path(pathBuffer.data()));
    }

    void OpenMarkdownDocument(const std::filesystem::path& selectedPath)
    {
        const std::wstring key = selectedPath.wstring();
        if (key.empty())
        {
            return;
        }

        std::error_code error;
        if (!std::filesystem::is_regular_file(selectedPath, error) || error)
        {
            PostError(L"无法打开该文件。");
            return;
        }

        if (!pageReady_ || !webView_)
        {
            pendingOpenPath_ = key;
            return;
        }

        const ULONGLONG now = GetTickCount64();
        if (key == lastOpenedPath_ &&
            now >= lastOpenedTick_ &&
            now - lastOpenedTick_ < 1000)
        {
            return;
        }

        const std::string markdown = ReadDocument(selectedPath);
        const auto fileSize = std::filesystem::file_size(selectedPath, error);
        if (markdown.empty() && !error && fileSize > 0)
        {
            PostError(L"文件读取失败。");
            return;
        }

        lastOpenedPath_ = key;
        lastOpenedTick_ = now;
        currentSourcePath_ = key;
        currentSourceName_ = selectedPath.filename().wstring();
        SetAssetMapping(selectedPath.parent_path().wstring());

        const std::string packed =
            "document-loaded|" +
            Base64Encode(WideToUtf8(currentSourceName_)) +
            "|" +
            Base64Encode(markdown) +
            "|1|" + WideToUtf8(assetRevision_);
        PostString(Utf8ToWide(packed));
    }

    void SetAssetMapping(const std::wstring& directory)
    {
        currentAssetDirectory_ = directory;
        // WebView2 may reuse a decoded image while the page survives a job.
        assetRevision_ = std::to_wstring(GetCurrentProcessId()) + L"-" +
            std::to_wstring(++assetMappingVersion_);
    }

    // ---- CLI 运行状态机（4.6） ----

    void StartNextCliTask()
    {
        KillTimer(window_, kCliWatchdogTimerId);

        if (cliIndex_ >= cliQueue_.size())
        {
            FinishCliRun();
            return;
        }

        const std::size_t order = cliQueue_[cliIndex_].first;
        const std::filesystem::path input = cliQueue_[cliIndex_].second;
        cliCurrentOrder_ = order;
        std::error_code error;
        const auto fileSize = std::filesystem::file_size(input, error);
        if (error)
        {
            // 不可读：按输入问题记录，不进渲染。
            cliCurrentInput_ = input.wstring();
            cliCurrentOutput_.clear();
            AppendCliResult(3, L"输入不可读");
            ++cliIndex_;
            StartNextCliTask();
            return;
        }

        const std::string markdown = ReadDocument(input);
        if (markdown.empty() && fileSize > 0)
        {
            AppendCliResult(3, L"输入读取失败");
            ++cliIndex_;
            StartNextCliTask();
            return;
        }

        SetAssetMapping(input.parent_path().wstring());

        // 强调色名字在宿主侧换成十六进制，页面只认 #rrggbb。
        const std::wstring accentHex = inkstone::AccentHex(cliOptions_.accent);
        std::wstring optionsJson =
            L"{\"theme\":\"" + cliOptions_.theme +
            L"\",\"accent\":\"" + (accentHex.empty() ? L"#b3422f" : accentHex) +
            L"\",\"paper\":\"" + cliOptions_.paper +
            L"\",\"orientation\":\"" + cliOptions_.orientation +
            L"\",\"margin\":\"" + cliOptions_.margin + L"\"}";

        ++cliJobId_;
        const std::string packed =
            "cli-job|" + std::to_string(cliJobId_) + "|" +
            Base64Encode(WideToUtf8(optionsJson)) + "|" +
            Base64Encode(WideToUtf8(input.filename().wstring())) + "|" +
            Base64Encode(std::string_view(markdown)) + "|" +
            WideToUtf8(assetRevision_);
        PostString(Utf8ToWide(packed));

        cliCurrentInput_ = input.wstring();
        cliCurrentOutput_ = std::filesystem::absolute(
            inkstone::DeriveOutputPath(input, cliOptions_)).wstring();
        cliCurrentFailedImages_ = 0;
        cliCurrentFailedFormulas_ = 0;
        cliCurrentFailedDiagrams_ = 0;
        cliTaskStart_ = GetTickCount64();
        cliTaskActive_ = true;
        // 500ms 粒度足够，且不会明显拖慢批量吞吐。
        SetTimer(window_, kCliWatchdogTimerId, 500, nullptr);
    }

    void HandleCliExportPdf(const std::wstring& message)
    {
        cliCurrentFailedImages_ = JsonIntegerValue(message, L"failedImages");
        cliCurrentFailedFormulas_ = JsonIntegerValue(message, L"failedFormulas");
        cliCurrentFailedDiagrams_ = JsonIntegerValue(message, L"failedDiagrams");

        PrintPdfTo(
            cliCurrentOutput_,
            JsonBooleanValue(message, L"landscape"),
            JsonStringValue(message, L"paper"),
            JsonStringValue(message, L"margin"),
            cliCurrentFailedImages_,
            cliCurrentFailedFormulas_,
            cliCurrentFailedDiagrams_,
            cliJobId_,
            [this](int code, const std::wstring& outcome) {
                if (code == 0)
                {
                    const bool partial = outcome == L"partial";
                    const int resultCode =
                        (partial && cliOptions_.strict) ? 7 : 0;
                    FinishCliTask(resultCode, outcome);
                    return;
                }
                FinishCliTask(code, outcome);
            });
    }

    // 记录当前任务结果并取下一个。超时路径不走这里：页面状态不可信，
    // 必须重新导航后再继续。
    void FinishCliTask(int code, const std::wstring& outcome)
    {
        cliTaskActive_ = false;
        KillTimer(window_, kCliWatchdogTimerId);
        AppendCliResult(code, outcome);
        ++cliIndex_;
        StartNextCliTask();
    }

    void AppendCliResult(int code, const std::wstring& outcome)
    {
        CliResult result;
        result.order = cliCurrentOrder_;
        result.input = cliCurrentInput_;
        result.output = cliCurrentOutput_;
        result.code = code;
        result.elapsedMs = GetTickCount64() - cliTaskStart_;
        result.failedImages = cliCurrentFailedImages_;
        result.failedFormulas = cliCurrentFailedFormulas_;
        result.failedDiagrams = cliCurrentFailedDiagrams_;

        if (code == 0 || code == 7)
        {
            result.status = outcome == L"partial"
                ? CliStatus::Partial
                : CliStatus::Success;
            std::error_code error;
            const auto size = std::filesystem::file_size(
                std::filesystem::path(cliCurrentOutput_), error);
            if (!error)
            {
                result.bytes = size;
            }
            result.message = outcome == L"partial" ? L"partial" : L"success";
        }
        else
        {
            result.status = CliStatus::Failed;
            result.output.clear();
            result.message = outcome;
        }
        cliResults_.push_back(std::move(result));
    }

    void OnCliWatchdog()
    {
        const ULONGLONG now = GetTickCount64();

        if (!pageReady_)
        {
            // 启动超时：页面始终不发 ready。
            if (now - cliRunStart_ > 30000)
            {
                WriteHeadlessError(L"页面未能在 30 秒内就绪。");
            }
            return;
        }
        if (!cliTaskActive_)
        {
            return;
        }

        const ULONGLONG limit =
            static_cast<ULONGLONG>(cliOptions_.timeoutSeconds) * 1000ULL;
        if (now - cliTaskStart_ <= limit)
        {
            return;
        }

        // 超时：记失败(6)，重新导航页面后再取下一个任务。
        cliTaskActive_ = false;
        KillTimer(window_, kCliWatchdogTimerId);
        AppendCliResult(6, L"转换超时");
        ++cliIndex_;
        ReloadCliPage();
    }

    void ReloadCliPage()
    {
        std::string pageSource = LoadTextResource(IDR_WEB_UI);
        if (pageSource.empty())
        {
            WriteHeadlessError(L"无法重新载入应用页面。");
            return;
        }
        const auto brandLogo = LoadBinaryResource(IDR_BRAND_LOGO);
        if (!brandLogo.empty())
        {
            ReplaceToken(
                pageSource,
                "__INKSTONE_BRAND_LOGO__",
                "data:image/png;base64," +
                    Base64Encode(std::string_view(
                        reinterpret_cast<const char*>(brandLogo.data()),
                        brandLogo.size())));
        }
        ReplaceToken(pageSource, "__INKSTONE_KATEX_CSS__", LoadTextResource(IDR_KATEX_CSS));
        ReplaceToken(pageSource, "__INKSTONE_KATEX_JS__", LoadTextResource(IDR_KATEX_JS));
        webView_->NavigateToString(Utf8ToWide(pageSource).c_str());
    }

    void FinishCliRun()
    {
        cliTaskActive_ = false;
        KillTimer(window_, kCliWatchdogTimerId);

        if (cliOptions_.json)
        {
            PrintCliJson();
        }
        else if (!cliOptions_.quiet)
        {
            PrintCliSummary();
        }
        else
        {
            // quiet：只输出失败文件的行
            PrintCliFailuresOnly();
        }

        PostQuitMessage(FirstCliFailureCode());
    }

    // 批量时取第一个失败文件的码（按输入顺序）。
    int FirstCliFailureCode()
    {
        for (const auto* result : OrderedCliResults())
        {
            if (result->code != 0)
            {
                return result->code;
            }
        }
        return 0;
    }

    std::vector<const CliResult*> OrderedCliResults() const
    {
        std::vector<const CliResult*> ordered;
        ordered.reserve(cliResults_.size());
        for (const auto& result : cliResults_)
        {
            ordered.push_back(&result);
        }
        std::stable_sort(
            ordered.begin(), ordered.end(),
            [](const CliResult* left, const CliResult* right) {
                return left->order < right->order;
            });
        return ordered;
    }

    // 人读汇总（CLI-05）。逐文件一行写 stdout，失败也走这一行。
    void PrintCliSummary()
    {
        const auto ordered = OrderedCliResults();
        const std::size_t total = ordered.size();
        std::size_t succeeded = 0;
        for (const auto* result : ordered)
        {
            if (result->code == 0 || result->code == 7)
            {
                ++succeeded;
            }
        }

        std::wstring text;
        for (std::size_t index = 0; index < total; ++index)
        {
            const CliResult& result = *ordered[index];
            const std::wstring name =
                std::filesystem::path(result.input).filename().wstring();
            text += L"[" + std::to_wstring(index + 1) + L"/" +
                    std::to_wstring(total) + L"] " + name + L" ";

            if (result.code == 0 || result.code == 7)
            {
                text += L"→ " + result.output + L"  (" +
                        FormatSize(result.bytes) + L", " +
                        FormatSeconds(result.elapsedMs) + L")";
                const std::wstring unrendered = DescribeUnrendered(result);
                if (!unrendered.empty())
                {
                    text += L" (" + unrendered + L")";
                }
            }
            else
            {
                text += L" 失败：" + result.message;
            }
            text += L"\n";
        }

        text += L"完成：" + std::to_wstring(succeeded) + L" 成功，" +
                std::to_wstring(total - succeeded) + L" 失败\n";
        inkstone::WriteStdOut(text);
    }

    // quiet：只输出失败文件的行。
    void PrintCliFailuresOnly()
    {
        std::wstring text;
        for (const auto* result : OrderedCliResults())
        {
            if (result->code == 0 || result->code == 7)
            {
                continue;
            }
            text += std::filesystem::path(result->input).filename().wstring() +
                    L" 失败：" + result->message + L"\n";
        }
        if (!text.empty())
        {
            inkstone::WriteStdOut(text);
        }
    }

    static std::wstring FormatSize(std::uintmax_t bytes)
    {
        wchar_t buffer[32];
        std::swprintf(buffer, std::size(buffer), L"%.1f KB",
                      static_cast<double>(bytes) / 1024.0);
        return buffer;
    }

    static std::wstring FormatSeconds(unsigned long long elapsedMs)
    {
        wchar_t buffer[32];
        std::swprintf(buffer, std::size(buffer), L"%.1fs",
                      static_cast<double>(elapsedMs) / 1000.0);
        return buffer;
    }

    static std::wstring DescribeUnrendered(const CliResult& result)
    {
        std::wstring text;
        if (result.failedImages > 0)
        {
            text += std::to_wstring(result.failedImages) + L" 张图片未加载";
        }
        if (result.failedFormulas > 0)
        {
            if (!text.empty())
            {
                text += L"、";
            }
            text += std::to_wstring(result.failedFormulas) + L" 个公式未渲染";
        }
        if (result.failedDiagrams > 0)
        {
            if (!text.empty())
            {
                text += L"、";
            }
            text += std::to_wstring(result.failedDiagrams) + L" 张图表未渲染";
        }
        return text;
    }

    // --json：一行 UTF-8，供程序解析（CLI-05）。
    void PrintCliJson()
    {
        const auto ordered = OrderedCliResults();
        bool ok = true;
        for (const auto* result : ordered)
        {
            if (result->code != 0)
            {
                ok = false;
                break;
            }
        }

        std::string json = ok
            ? "{\"ok\":true,\"results\":["
            : "{\"ok\":false,\"results\":[";
        for (std::size_t index = 0; index < ordered.size(); ++index)
        {
            const CliResult& result = *ordered[index];
            if (index > 0)
            {
                json += ",";
            }
            json += "{\"input\":\"" +
                    inkstone::JsonEscape(inkstone::WideToUtf8(result.input)) +
                    "\",\"output\":\"" +
                    inkstone::JsonEscape(inkstone::WideToUtf8(result.output)) +
                    "\",\"status\":\"" +
                    (result.status == CliStatus::Success
                        ? "success"
                        : result.status == CliStatus::Partial
                            ? "partial"
                            : "failed") +
                    "\"";
            if (result.code == 0 || result.code == 7)
            {
                json += ",\"failedImages\":" + std::to_string(result.failedImages) +
                        ",\"failedFormulas\":" +
                        std::to_string(result.failedFormulas) +
                        ",\"failedDiagrams\":" +
                        std::to_string(result.failedDiagrams) +
                        ",\"bytes\":" + std::to_string(result.bytes) +
                        ",\"elapsedMs\":" + std::to_string(result.elapsedMs);
            }
            else
            {
                json += ",\"code\":" + std::to_string(result.code) +
                        ",\"message\":\"" +
                        inkstone::JsonEscape(inkstone::WideToUtf8(result.message)) +
                        "\"";
            }
            json += "}";
        }
        json += "]}\n";
        inkstone::WriteStdOut(inkstone::Utf8ToWide(json));
    }

    void ClearAssetMapping()
    {
        currentAssetDirectory_.clear();
        assetRevision_.clear();
    }

    void ExportPdf(const std::wstring& message)
    {
        lastExportSucceeded_ = false;
        lastExportPath_.clear();

        std::wstring outputName = currentSourceName_.empty()
            ? L"未命名.pdf"
            : std::filesystem::path(currentSourceName_).replace_extension(L".pdf").wstring();

        std::vector<wchar_t> pathBuffer(32768, L'\0');
        std::copy_n(
            outputName.c_str(),
            std::min(outputName.size(), pathBuffer.size() - 1),
            pathBuffer.data());

        const std::filesystem::path initialDirectory =
            currentSourcePath_.empty()
            ? std::filesystem::path()
            : std::filesystem::path(currentSourcePath_).parent_path();

        OPENFILENAMEW dialog{};
        dialog.lStructSize = sizeof(dialog);
        dialog.hwndOwner = window_;
        dialog.lpstrFilter = L"PDF 文件 (*.pdf)\0*.pdf\0";
        dialog.lpstrFile = pathBuffer.data();
        dialog.nMaxFile = static_cast<DWORD>(pathBuffer.size());
        dialog.lpstrTitle = L"导出 PDF";
        dialog.lpstrDefExt = L"pdf";
        dialog.lpstrInitialDir = initialDirectory.empty()
            ? nullptr
            : initialDirectory.c_str();
        dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

        if (!GetSaveFileNameW(&dialog))
        {
            PostExportState(
                false,
                false,
                true,
                L"已取消导出，未写入文件。",
                L"",
                L"cancelled");
            return;
        }

        const bool landscape = JsonBooleanValue(message, L"landscape");
        const std::wstring paper = JsonStringValue(message, L"paper");
        const std::wstring marginName = JsonStringValue(message, L"margin");
        const int failedImages = JsonIntegerValue(message, L"failedImages");

        PrintPdfTo(
            std::wstring(pathBuffer.data()),
            landscape,
            paper,
            marginName,
            failedImages,
            0,
            0,
            0);
    }

    // 公共打印路径：界面与 CLI 共用。先写临时文件，成功后原子替换，
    // 目标被占用或失败时不留下半截文件。completion 收到退出码
    // （0 成功、1 打印失败、4 输出写入失败）与说明。
    void PrintPdfTo(
        const std::wstring& outputPath,
        bool landscape,
        const std::wstring& paper,
        const std::wstring& marginName,
        int failedImages,
        int failedFormulas,
        int failedDiagrams,
        int jobId,
        const std::function<void(int, const std::wstring&)>& completion = {})
    {
        ComPtr<ICoreWebView2Environment6> environment6;
        ComPtr<ICoreWebView2_7> webView7;
        ComPtr<ICoreWebView2PrintSettings> settings;
        if (FAILED(environment_->QueryInterface(
                IID_ICoreWebView2Environment6,
                reinterpret_cast<void**>(environment6.Put()))) ||
            FAILED(webView_->QueryInterface(
                IID_ICoreWebView2_7,
                reinterpret_cast<void**>(webView7.Put()))) ||
            !environment6 ||
            !webView7 ||
            FAILED(environment6->CreatePrintSettings(settings.Put())) ||
            !settings)
        {
            if (completion)
            {
                completion(false, L"当前 WebView2 Runtime 不支持 PDF 导出。");
            }
            else
            {
                PostError(L"当前 WebView2 Runtime 不支持 PDF 导出，请更新后重试。");
            }
            return;
        }

        settings->put_Orientation(
            landscape
                ? COREWEBVIEW2_PRINT_ORIENTATION_LANDSCAPE
                : COREWEBVIEW2_PRINT_ORIENTATION_PORTRAIT);
        settings->put_ShouldPrintBackgrounds(TRUE);
        settings->put_ShouldPrintHeaderAndFooter(FALSE);
        settings->put_ScaleFactor(1.0);

        if (paper == L"letter")
        {
            settings->put_PageWidth(8.5);
            settings->put_PageHeight(11.0);
        }
        else
        {
            settings->put_PageWidth(8.2677);
            settings->put_PageHeight(11.6929);
        }

        const double margin = marginName == L"narrow"
            ? 0.39
            : marginName == L"wide"
                ? 0.98
                : 0.66;
        settings->put_MarginTop(margin);
        settings->put_MarginBottom(margin);
        settings->put_MarginLeft(margin);
        settings->put_MarginRight(margin);

        const std::filesystem::path temporaryPath =
            std::filesystem::path(outputPath).concat(L".inkstone-tmp");
        std::error_code removeError;
        std::filesystem::remove(temporaryPath, removeError);

        const auto reported = std::make_shared<std::atomic<bool>>(false);
        const auto finish = [this, outputPath, temporaryPath, failedImages,
                             failedFormulas, failedDiagrams, jobId, completion,
                             reported](HRESULT printResult, BOOL printed) {
            if (reported->exchange(true))
            {
                return;
            }

            if (SUCCEEDED(printResult) && printed)
            {
                if (!MoveFileExW(
                        temporaryPath.c_str(),
                        outputPath.c_str(),
                        MOVEFILE_REPLACE_EXISTING))
                {
                    std::error_code cleanup;
                    std::filesystem::remove(temporaryPath, cleanup);
                    if (completion)
                    {
                        completion(4, L"输出写入失败，目标文件可能被其他程序占用。");
                    }
                    else
                    {
                        PostExportState(
                            false, false, false,
                            L"PDF 生成失败，无法写入目标文件。", L"", L"failed");
                    }
                    return;
                }
            }
            else
            {
                std::error_code cleanup;
                std::filesystem::remove(temporaryPath, cleanup);
            }

            if (!completion)
            {
                const bool partial = failedImages + failedFormulas +
                                     failedDiagrams > 0;
                const std::wstring messageText = SUCCEEDED(printResult) && printed
                    ? (partial
                        ? L"PDF 已生成，但有 " + std::to_wstring(
                              failedImages + failedFormulas + failedDiagrams) +
                              L" 项内容未能加载。文件：" + outputPath
                        : L"PDF 已生成：" + outputPath)
                    : (FAILED(printResult)
                        ? L"PDF 生成失败（" + FormatError(printResult) +
                              L"）。请检查输出路径是否可写后重试。"
                        : L"PDF 生成失败，打印未完成。请检查输出路径后重试。");
                lastExportPath_ = (SUCCEEDED(printResult) && printed)
                    ? outputPath
                    : std::wstring();
                lastExportSucceeded_ = SUCCEEDED(printResult) && printed;
                PostExportState(
                    false,
                    SUCCEEDED(printResult) && printed,
                    false,
                    messageText,
                    lastExportPath_,
                    SUCCEEDED(printResult) && printed
                        ? (partial ? L"partial" : L"success")
                        : L"failed");
                return;
            }

            if (SUCCEEDED(printResult) && printed)
            {
                const bool partial = failedImages + failedFormulas +
                                     failedDiagrams > 0;
                completion(0, partial ? L"partial" : L"success");
            }
            else
            {
                completion(
                    1,
                    FAILED(printResult)
                        ? FormatError(printResult)
                        : L"打印未完成。");
            }
        };

        auto* handler = new PrintCompletedHandler(
            [finish](HRESULT printResult, BOOL printed) {
                finish(printResult, printed);
                return S_OK;
            });
        const HRESULT printResult =
            webView7->PrintToPdf(temporaryPath.c_str(), settings.Get(), handler);
        handler->Release();

        if (FAILED(printResult))
        {
            finish(printResult, FALSE);
        }
    }

    void InstallFileDrop()
    {
        if (!dropTarget_)
        {
            dropTarget_ = new FileDropTarget(this);
        }
        AttachFileDropWindows();
    }

    void AttachFileDropWindows()
    {
        if (!window_ || !dropTarget_)
        {
            return;
        }

        RegisterHostDrop(window_);
        if (controller4_ && !externalDropSuppressed_)
        {
            controller4_->put_AllowExternalDrop(FALSE);
        }
        EnumChildWindows(
            window_,
            &NativeApplication::EnumDropChild,
            reinterpret_cast<LPARAM>(this));
        if (ChildDropCount() > 0)
        {
            externalDropSuppressed_ = true;
            return;
        }
        if (!externalDropSuppressed_ && controller4_)
        {
            // 子窗口还没出现，或无法接管拖放。把外部拖放交回页面，
            // 页面会用 postMessageWithAdditionalObjects 把 File 交给宿主取路径。
            controller4_->put_AllowExternalDrop(TRUE);
        }
    }

    bool RegisterHostDrop(HWND hwnd)
    {
        if (!hwnd || !dropTarget_)
        {
            return false;
        }
        if (registeredDropWindows_.count(hwnd) != 0)
        {
            return true;
        }

        HRESULT result = RegisterDragDrop(hwnd, dropTarget_);
        if (result == DRAGDROP_E_ALREADYREGISTERED)
        {
            RevokeDragDrop(hwnd);
            result = RegisterDragDrop(hwnd, dropTarget_);
        }
        if (FAILED(result))
        {
            return false;
        }

        registeredDropWindows_.insert(hwnd);
        DragAcceptFiles(hwnd, TRUE);
        return true;
    }

    std::size_t ChildDropCount() const
    {
        std::size_t count = 0;
        for (HWND hwnd : registeredDropWindows_)
        {
            if (hwnd != window_)
            {
                ++count;
            }
        }
        return count;
    }

    static BOOL CALLBACK EnumDropChild(HWND child, LPARAM parameter)
    {
        auto* application = reinterpret_cast<NativeApplication*>(parameter);
        if (application)
        {
            application->RegisterHostDrop(child);
        }
        return TRUE;
    }

    void ShutdownFileDrop()
    {
        dropHover_ = false;
        for (HWND hwnd : registeredDropWindows_)
        {
            RevokeDragDrop(hwnd);
        }
        registeredDropWindows_.clear();
        if (dropTarget_)
        {
            dropTarget_->Release();
            dropTarget_ = nullptr;
        }
    }

    void SetDropHover(bool active)
    {
        if (dropHover_ == active)
        {
            return;
        }
        dropHover_ = active;
        PostString(active ? L"drop-hover|1" : L"drop-hover|0");
    }

    void HandleWmDropFiles(HDROP drop)
    {
        HandleDroppedFiles(drop);
        if (drop)
        {
            DragFinish(drop);
        }
    }

    void HandleDroppedFiles(HDROP drop)
    {
        SetDropHover(false);
        if (!drop)
        {
            return;
        }

        const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        std::wstring chosen;
        UINT seen = 0;
        for (UINT index = 0; index < count; ++index)
        {
            const UINT length = DragQueryFileW(drop, index, nullptr, 0);
            if (length == 0)
            {
                continue;
            }
            std::vector<wchar_t> buffer(static_cast<std::size_t>(length) + 1, L'\0');
            DragQueryFileW(drop, index, buffer.data(), length + 1);
            const std::wstring path(buffer.data());
            ++seen;
            std::error_code error;
            if (std::filesystem::is_directory(path, error))
            {
                continue;
            }
            if (IsMarkdownPath(path))
            {
                chosen = std::move(path);
                break;
            }
        }

        if (chosen.empty())
        {
            PostError(seen == 0
                ? L"没有读到可打开的文件。"
                : L"请拖入 .md、.markdown 或 .txt 文件。");
            return;
        }
        OpenMarkdownDocument(std::filesystem::path(chosen));
    }

    void RevealInExplorer(const std::wstring& path)
    {
        if (path.empty() || !lastExportSucceeded_)
        {
            return;
        }
        const std::wstring parameters = L"/select,\"" + path + L"\"";
        const auto launched = ShellExecuteW(
            window_,
            L"open",
            L"explorer.exe",
            parameters.c_str(),
            nullptr,
            SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(launched) <= 32)
        {
            PostError(L"无法打开资源管理器。");
        }
    }

    void PostString(const std::wstring& message)
    {
        if (webView_)
        {
            webView_->PostWebMessageAsString(message.c_str());
        }
    }

    void PostError(const std::wstring& message)
    {
        const std::string encoded = Base64Encode(WideToUtf8(message));
        PostString(Utf8ToWide("error|" + encoded));
    }

    void PostExportState(
        bool busy,
        bool success,
        bool cancelled,
        const std::wstring& message,
        const std::wstring& path = L"",
        const std::wstring& outcome = L"")
    {
        const std::string packed =
            "export-state|" +
            std::string(busy ? "1" : "0") +
            "|" +
            std::string(success ? "1" : "0") +
            "|" +
            std::string(cancelled ? "1" : "0") +
            "|" +
            Base64Encode(WideToUtf8(message)) +
            "|" +
            Base64Encode(WideToUtf8(path)) +
            "|" +
            WideToUtf8(outcome);
        PostString(Utf8ToWide(packed));
    }

    void ResizeWebView()
    {
        if (!controller_ || !window_)
        {
            return;
        }
        RECT bounds{};
        GetClientRect(window_, &bounds);
        controller_->put_Bounds(bounds);
    }

    void ShowStartupError(const std::wstring& message)
    {
        if (cliMode_)
        {
            // CLI 路径上不允许 MessageBox：写 stderr 后以退出码 5 结束。
            WriteHeadlessError(message);
        }
        MessageBoxW(
            window_,
            message.c_str(),
            L"墨印无法启动",
            MB_OK | MB_ICONERROR);
    }

    HINSTANCE instance_ = nullptr;
    HWND window_ = nullptr;
    HMODULE loaderModule_ = nullptr;
    ComPtr<ICoreWebView2Environment> environment_;
    ComPtr<ICoreWebView2Controller> controller_;
    ComPtr<ICoreWebView2> webView_;
    EventRegistrationToken messageToken_{};
    EventRegistrationToken resourceRequestToken_{};
    std::wstring currentSourcePath_;
    std::wstring currentAssetDirectory_;
    std::wstring assetRevision_;
    std::uint64_t assetMappingVersion_ = 0;
    std::wstring currentSourceName_ = L"未命名.md";
    std::wstring pendingOpenPath_;
    std::wstring pendingOpenError_;
    std::wstring lastOpenedPath_;
    std::wstring lastExportPath_;
    ULONGLONG lastOpenedTick_ = 0;
    bool pageReady_ = false;
    bool lastExportSucceeded_ = false;
    bool cliMode_ = false;
    // CLI 运行状态（4.6 状态机）
    inkstone::CliOptions cliOptions_;
    std::vector<std::pair<std::size_t, std::filesystem::path>> cliQueue_; // 待转换
    std::vector<CliResult> cliResults_;
    std::size_t cliIndex_ = 0;
    std::size_t cliCurrentOrder_ = 0;
    int cliJobId_ = 0;
    std::wstring cliCurrentInput_;
    std::wstring cliCurrentOutput_;
    ULONGLONG cliTaskStart_ = 0;
    ULONGLONG cliRunStart_ = 0;
    bool cliTaskActive_ = false;
    int cliCurrentFailedImages_ = 0;
    int cliCurrentFailedFormulas_ = 0;
    int cliCurrentFailedDiagrams_ = 0;
    bool dropHover_ = false;
    bool externalDropSuppressed_ = false;
    FileDropTarget* dropTarget_ = nullptr;
    ComPtr<ICoreWebView2Controller4> controller4_;
    std::unordered_set<HWND> registeredDropWindows_;
};

HRESULT STDMETHODCALLTYPE FileDropTarget::QueryInterface(REFIID iid, void** object)
{
    if (!object)
    {
        return E_POINTER;
    }
    if (IsEqualIID(iid, IID_IUnknown) || IsEqualIID(iid, IID_IDropTarget))
    {
        *object = static_cast<IDropTarget*>(this);
        AddRef();
        return S_OK;
    }
    *object = nullptr;
    return E_NOINTERFACE;
}

ULONG STDMETHODCALLTYPE FileDropTarget::AddRef()
{
    return static_cast<ULONG>(InterlockedIncrement(&references_));
}

ULONG STDMETHODCALLTYPE FileDropTarget::Release()
{
    const auto references = static_cast<ULONG>(InterlockedDecrement(&references_));
    if (references == 0)
    {
        delete this;
    }
    return references;
}

HRESULT STDMETHODCALLTYPE FileDropTarget::DragEnter(
    IDataObject* dataObject,
    DWORD,
    POINTL,
    DWORD* effect)
{
    acceptsDrop_ = HasFileDrop(dataObject);
    if (effect)
    {
        *effect = acceptsDrop_ ? DROPEFFECT_COPY : DROPEFFECT_NONE;
    }
    if (acceptsDrop_ && application_)
    {
        application_->SetDropHover(true);
    }
    return S_OK;
}

HRESULT STDMETHODCALLTYPE FileDropTarget::DragOver(DWORD, POINTL, DWORD* effect)
{
    if (effect)
    {
        *effect = acceptsDrop_ ? DROPEFFECT_COPY : DROPEFFECT_NONE;
    }
    return S_OK;
}

HRESULT STDMETHODCALLTYPE FileDropTarget::DragLeave()
{
    if (acceptsDrop_ && application_)
    {
        application_->SetDropHover(false);
    }
    acceptsDrop_ = false;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE FileDropTarget::Drop(
    IDataObject* dataObject,
    DWORD,
    POINTL,
    DWORD* effect)
{
    acceptsDrop_ = false;
    if (application_)
    {
        application_->SetDropHover(false);
    }
    if (effect)
    {
        *effect = DROPEFFECT_NONE;
    }
    if (!dataObject)
    {
        return S_OK;
    }

    FORMATETC format{};
    format.cfFormat = CF_HDROP;
    format.dwAspect = DVASPECT_CONTENT;
    format.lindex = -1;
    format.tymed = TYMED_HGLOBAL;
    STGMEDIUM medium{};
    if (FAILED(dataObject->GetData(&format, &medium)))
    {
        return S_OK;
    }
    if (medium.tymed == TYMED_HGLOBAL && medium.hGlobal && application_)
    {
        application_->HandleDroppedFiles(static_cast<HDROP>(medium.hGlobal));
        if (effect)
        {
            *effect = DROPEFFECT_COPY;
        }
    }
    ReleaseStgMedium(&medium);
    return S_OK;
}

// CLI-03 预检的产出：可转换队列与预检失败记录。
struct CliPreflight
{
    // (命令行输入顺序, 绝对化输入路径)
    std::vector<std::pair<std::size_t, std::filesystem::path>> inputs;
    std::vector<CliResult> failures;
    std::wstring collisionError; // 同名输出冲突，非空即用法错误
};

} // namespace

// CLI-03 预检：展开通配符、绝对化，逐个校验输入与输出。失败的输入
// 不进队列，结果直接进汇总（退出码 3 / 4）。
CliPreflight PreflightCliInputs(const inkstone::CliOptions& options)
{
    CliPreflight preflight;

    std::vector<std::filesystem::path> inputs;
    for (const auto& pattern : options.inputs)
    {
        bool hadWildcard = false;
        const auto expanded = inkstone::ExpandWildcards(
            std::filesystem::path(pattern),
            hadWildcard);
        if (hadWildcard)
        {
            inputs.insert(inputs.end(), expanded.begin(), expanded.end());
        }
        else
        {
            inputs.push_back(std::filesystem::path(pattern));
        }
    }

    // 同名输出冲突：两个输入推导出同一输出路径，按用法错误处理（2）。
    std::unordered_map<std::wstring, std::wstring> seenOutputs;
    for (const auto& raw : inputs)
    {
        const std::filesystem::path input = std::filesystem::absolute(raw);
        const std::wstring output = std::filesystem::absolute(
            inkstone::DeriveOutputPath(input, options)).wstring();
        const auto [iterator, inserted] =
            seenOutputs.emplace(output, input.wstring());
        if (!inserted)
        {
            preflight.collisionError =
                L"多个输入会写入同一输出文件：" + output +
                L"（" + iterator->second + L" 与 " + input.wstring() +
                L"）。请使用 --out-dir 或分别指定 -o。";
            return preflight;
        }
    }

    for (std::size_t order = 0; order < inputs.size(); ++order)
    {
        CliResult failure;
        const std::filesystem::path input =
            std::filesystem::absolute(inputs[order]);
        failure.input = input.wstring();
        failure.order = order;

        std::error_code error;
        if (!std::filesystem::is_regular_file(input, error) || error)
        {
            failure.code = 3;
            failure.message = L"文件不存在";
            preflight.failures.push_back(std::move(failure));
            continue;
        }
        if (!IsMarkdownPath(input))
        {
            failure.code = 3;
            failure.message = L"不支持的扩展名（仅 .md / .markdown / .txt）";
            preflight.failures.push_back(std::move(failure));
            continue;
        }

        const std::filesystem::path output = std::filesystem::absolute(
            inkstone::DeriveOutputPath(input, options));
        failure.output = output.wstring();

        const std::filesystem::path directory = output.parent_path();
        if (!directory.empty())
        {
            std::filesystem::create_directories(directory, error);
        }
        std::error_code directoryError;
        const bool directoryUsable = directory.empty() ||
            (std::filesystem::is_directory(directory, directoryError) &&
             !directoryError);
        if (!directoryUsable)
        {
            failure.code = 4;
            failure.message = L"输出目录不可用";
            preflight.failures.push_back(std::move(failure));
            continue;
        }

        std::error_code existsError;
        if (options.noOverwrite &&
            std::filesystem::exists(output, existsError) && !existsError)
        {
            failure.code = 4;
            failure.message = L"输出已存在（--no-overwrite）";
            preflight.failures.push_back(std::move(failure));
            continue;
        }

        preflight.inputs.emplace_back(order, input);
    }
    return preflight;
}

int RunCliConvert(HINSTANCE instance, const inkstone::CliParseResult& parsed)
{
    inkstone::AttachConsoleForOutput();

    const auto preflight = PreflightCliInputs(parsed.invocation.options);

    if (!preflight.collisionError.empty())
    {
        // 同名输出冲突是用法错误（2），与预检失败分开。
        inkstone::WriteStdError(
            preflight.collisionError + L" 使用 --help 查看用法。\n");
        return 2;
    }

    if (preflight.inputs.empty())
    {
        // 全部输入预检失败：不创建窗口、不碰 WebView2。
        NativeApplication reporter(instance);
        reporter.StartCli(
            parsed.invocation.options, {}, preflight.failures);
        return reporter.ReportCliFailures();
    }

    const HRESULT oleResult = OleInitialize(nullptr);
    if (FAILED(oleResult))
    {
        inkstone::WriteStdError(L"无法初始化 Windows COM 环境。\n");
        return 5;
    }

    int exitCode = 1;
    {
        NativeApplication application(instance);
        application.StartCli(
            parsed.invocation.options,
            preflight.inputs,
            preflight.failures);
        if (application.CreateMainWindow())
        {
            exitCode = application.Run();
        }
        else
        {
            // CreateMainWindow 失败通常已由 ShowStartupError 以退出码 5
            // 结束；这里是不到的保护分支。
            exitCode = 5;
        }
    }
    OleUninitialize();
    return exitCode;
}

int WINAPI wWinMain(
    HINSTANCE instance,
    HINSTANCE,
    PWSTR,
    int)
{
    // CLI-01：命令行分流在初始化 OLE、创建窗口之前完成。
    // CommandLineToArgvW 的首元素是程序路径，解析器按标准 argv 语义接收其余参数。
    int argumentCount = 0;
    PWSTR* argumentList = CommandLineToArgvW(GetCommandLineW(), &argumentCount);
    std::vector<std::wstring> arguments;
    if (argumentList)
    {
        if (argumentCount > 1)
        {
            arguments.assign(argumentList + 1, argumentList + argumentCount);
        }
        LocalFree(argumentList);
    }

    const auto parsed = inkstone::ParseCommandLine(arguments);
    if (!parsed.ok)
    {
        inkstone::AttachConsoleForOutput();
        const std::wstring& error = parsed.error;
        const bool punctuated = !error.empty() &&
            (error.back() == L'。' || error.back() == L'.');
        inkstone::WriteStdError(
            error + (punctuated ? L"" : L"。") + L"使用 --help 查看用法。\n");
        return 2;
    }

    switch (parsed.invocation.action)
    {
    case inkstone::CliAction::Help:
        inkstone::AttachConsoleForOutput();
        inkstone::WriteStdOut(inkstone::HelpText());
        return 0;
    case inkstone::CliAction::Version:
        inkstone::AttachConsoleForOutput();
        inkstone::WriteStdOut(inkstone::VersionText());
        return 0;
    case inkstone::CliAction::Convert:
        return RunCliConvert(instance, parsed);
    default:
        break;
    }

    const auto setDpiAwareness = reinterpret_cast<BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT)>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext"));
    if (setDpiAwareness)
    {
        setDpiAwareness(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }

    // RegisterDragDrop 需要 OLE。OleInitialize 在 STA 上同时完成 COM 初始化。
    const HRESULT oleResult = OleInitialize(nullptr);
    if (FAILED(oleResult))
    {
        MessageBoxW(
            nullptr,
            L"无法初始化 Windows COM 环境。",
            L"墨印无法启动",
            MB_OK | MB_ICONERROR);
        return 1;
    }

    int exitCode = 1;
    {
        NativeApplication application(instance);
        if (parsed.invocation.action == inkstone::CliAction::GuiOpen)
        {
            // CLI-02：唯一位置参数按当前工作目录绝对化。存在且扩展名
            // 支持时交给页面自动打开；否则仍开界面，ready 后提示。
            const std::filesystem::path openPath(parsed.invocation.openPath);
            std::error_code error;
            const std::filesystem::path absolute =
                std::filesystem::absolute(openPath, error);
            if (error ||
                !std::filesystem::is_regular_file(absolute, error) ||
                error ||
                !IsMarkdownPath(absolute))
            {
                application.SetPendingOpenError(
                    L"无法打开该文件：请选择 .md、.markdown 或 .txt 文件。");
            }
            else
            {
                application.SetPendingOpenPath(absolute.wstring());
            }
        }
        if (application.CreateMainWindow())
        {
            exitCode = application.Run();
        }
    }

    OleUninitialize();
    return exitCode;
}
