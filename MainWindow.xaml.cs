using System.Reflection;
using System.Text.Json;
using System.IO;
using System.Windows;
using Microsoft.Web.WebView2.Core;
using Microsoft.Win32;

namespace InkstonePdf;

public partial class MainWindow : Window
{
    private const string EmbeddedPageName = "InkstonePdf.web.index.html";
    private readonly MarkdownDocumentRenderer _renderer = new();
    private string? _sourcePath;
    private string _sourceName = "未命名.md";

    public MainWindow()
    {
        InitializeComponent();
        Loaded += OnLoaded;
    }

    private async void OnLoaded(object sender, RoutedEventArgs e)
    {
        try
        {
            var userDataFolder = Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                "InkstonePdf",
                "WebView2");
            var environment = await CoreWebView2Environment.CreateAsync(userDataFolder: userDataFolder);
            await Browser.EnsureCoreWebView2Async(environment);
            ConfigureBrowser();
            Browser.NavigateToString(ReadEmbeddedPage());
        }
        catch (WebView2RuntimeNotFoundException)
        {
            MessageBox.Show(
                "没有检测到 Microsoft Edge WebView2 Runtime。请安装 WebView2 Runtime 后重新启动。",
                "墨印无法启动",
                MessageBoxButton.OK,
                MessageBoxImage.Error);
            Close();
        }
        catch (Exception ex)
        {
            MessageBox.Show(
                $"程序启动失败：{ex.Message}",
                "墨印无法启动",
                MessageBoxButton.OK,
                MessageBoxImage.Error);
            Close();
        }
    }

    private void ConfigureBrowser()
    {
        Browser.CoreWebView2.Settings.AreDevToolsEnabled = false;
        Browser.CoreWebView2.Settings.AreDefaultContextMenusEnabled = false;
        Browser.CoreWebView2.Settings.IsStatusBarEnabled = false;
        Browser.CoreWebView2.WebMessageReceived += OnWebMessageReceived;
    }

    private static string ReadEmbeddedPage()
    {
        using var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream(EmbeddedPageName)
            ?? throw new InvalidOperationException("找不到内嵌界面资源。");
        using var reader = new StreamReader(stream);
        return reader.ReadToEnd();
    }

    private async void OnWebMessageReceived(object? sender, CoreWebView2WebMessageReceivedEventArgs e)
    {
        try
        {
            using var document = JsonDocument.Parse(e.WebMessageAsJson);
            var root = document.RootElement;
            var type = AppMessage.GetString(root, "type");

            switch (type)
            {
                case "ready":
                    PostMessage(new { type = "host-ready" });
                    break;
                case "select-file":
                    await SelectMarkdownFileAsync();
                    break;
                case "import-content":
                    await ImportDroppedDocumentAsync(root);
                    break;
                case "render-markdown":
                    await RenderMarkdownAsync(root);
                    break;
                case "export-pdf":
                    await ExportPdfAsync(root);
                    break;
            }
        }
        catch (Exception ex)
        {
            PostMessage(new { type = "error", message = ex.Message });
        }
    }

    private async Task SelectMarkdownFileAsync()
    {
        var dialog = new OpenFileDialog
        {
            Title = "选择 Markdown 文件",
            Filter = "Markdown 文件 (*.md;*.markdown)|*.md;*.markdown|文本文件 (*.txt)|*.txt|所有文件 (*.*)|*.*",
            CheckFileExists = true,
            Multiselect = false
        };

        if (dialog.ShowDialog(this) != true)
        {
            return;
        }

        var markdown = await File.ReadAllTextAsync(dialog.FileName);
        _sourcePath = dialog.FileName;
        _sourceName = Path.GetFileName(dialog.FileName);
        var html = await _renderer.RenderAsync(markdown, _sourcePath);

        PostMessage(new
        {
            type = "document-loaded",
            name = _sourceName,
            path = _sourcePath,
            markdown,
            html
        });
    }

    private async Task ImportDroppedDocumentAsync(JsonElement root)
    {
        var markdown = AppMessage.GetString(root, "markdown") ?? string.Empty;
        var suppliedName = AppMessage.GetString(root, "name");

        _sourcePath = null;
        _sourceName = string.IsNullOrWhiteSpace(suppliedName) ? "未命名.md" : suppliedName;

        PostMessage(new
        {
            type = "document-loaded",
            name = _sourceName,
            path = (string?)null,
            markdown,
            html = await _renderer.RenderAsync(markdown, null)
        });
    }

    private async Task RenderMarkdownAsync(JsonElement root)
    {
        var markdown = AppMessage.GetString(root, "markdown") ?? string.Empty;
        var requestId = AppMessage.GetInt32(root, "requestId");
        PostMessage(new
        {
            type = "render-result",
            requestId,
            html = await _renderer.RenderAsync(markdown, _sourcePath)
        });
    }

    private async Task ExportPdfAsync(JsonElement root)
    {
        var outputName = Path.ChangeExtension(_sourceName, ".pdf");
        var failedImages = AppMessage.GetInt32(root, "failedImages");
        var dialog = new SaveFileDialog
        {
            Title = "导出 PDF",
            Filter = "PDF 文件 (*.pdf)|*.pdf",
            FileName = outputName,
            AddExtension = true,
            DefaultExt = ".pdf",
            OverwritePrompt = true
        };

        if (!string.IsNullOrWhiteSpace(_sourcePath))
        {
            dialog.InitialDirectory = Path.GetDirectoryName(_sourcePath);
        }

        if (dialog.ShowDialog(this) != true)
        {
            PostMessage(new { type = "export-state", busy = false, cancelled = true });
            return;
        }

        PostMessage(new { type = "export-state", busy = true, message = "正在排版并生成 PDF…" });

        var settings = Browser.CoreWebView2.Environment.CreatePrintSettings();
        settings.Orientation = AppMessage.GetBoolean(root, "landscape")
            ? CoreWebView2PrintOrientation.Landscape
            : CoreWebView2PrintOrientation.Portrait;
        settings.ShouldPrintBackgrounds = true;
        settings.ShouldPrintHeaderAndFooter = false;
        settings.ScaleFactor = 1.0;

        var paper = AppMessage.GetString(root, "paper") ?? "a4";
        (settings.PageWidth, settings.PageHeight) = paper == "letter"
            ? (8.5, 11.0)
            : (8.2677, 11.6929);

        var margin = (AppMessage.GetString(root, "margin") ?? "normal") switch
        {
            "narrow" => 0.39,
            "wide" => 0.98,
            _ => 0.66
        };
        settings.MarginTop = margin;
        settings.MarginBottom = margin;
        settings.MarginLeft = margin;
        settings.MarginRight = margin;

        var succeeded = await Browser.CoreWebView2.PrintToPdfAsync(dialog.FileName, settings);
        PostMessage(succeeded
            ? new
            {
                type = "export-state",
                busy = false,
                success = true,
                message = failedImages > 0
                    ? $"PDF 已生成，但有 {failedImages} 张图片加载失败。"
                    : "PDF 已生成",
                path = dialog.FileName
            }
            : new
            {
                type = "export-state",
                busy = false,
                success = false,
                message = "PDF 生成失败，请检查输出路径后重试。"
            });
    }

    private void PostMessage(object payload)
    {
        Browser.CoreWebView2.PostWebMessageAsJson(JsonSerializer.Serialize(payload));
    }
}
