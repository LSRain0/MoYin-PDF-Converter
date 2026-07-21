using System.Net;
using System.Text.RegularExpressions;
using System.IO;
using Markdig;

namespace InkstonePdf;

internal sealed partial class MarkdownDocumentRenderer
{
    private readonly MarkdownPipeline _pipeline = new MarkdownPipelineBuilder()
        .UseAdvancedExtensions()
        .DisableHtml()
        .Build();

    public string Render(string markdown, string? sourcePath)
    {
        var html = Markdown.ToHtml(markdown ?? string.Empty, _pipeline);
        return EmbedLocalImages(html, sourcePath);
    }

    private static string EmbedLocalImages(string html, string? sourcePath)
    {
        if (string.IsNullOrWhiteSpace(sourcePath))
        {
            return html;
        }

        var sourceDirectory = Path.GetDirectoryName(sourcePath);
        if (string.IsNullOrWhiteSpace(sourceDirectory))
        {
            return html;
        }

        return ImageSourceRegex().Replace(html, match =>
        {
            var source = WebUtility.HtmlDecode(match.Groups[2].Value);

            try
            {
                string imagePath;
                if (Uri.TryCreate(source, UriKind.Absolute, out var absoluteUri))
                {
                    if (!absoluteUri.IsFile)
                    {
                        return match.Value;
                    }

                    imagePath = absoluteUri.LocalPath;
                }
                else
                {
                    var relativePath = source.Replace('/', Path.DirectorySeparatorChar);
                    imagePath = Path.GetFullPath(Path.Combine(sourceDirectory, relativePath));
                }

                var imageInfo = new FileInfo(imagePath);
                if (!imageInfo.Exists || imageInfo.Length > 25 * 1024 * 1024 ||
                    !TryGetImageMimeType(imagePath, out var mimeType))
                {
                    return match.Value;
                }

                var bytes = File.ReadAllBytes(imagePath);
                var dataUri = $"data:{mimeType};base64,{Convert.ToBase64String(bytes)}";
                return $"{match.Groups[1].Value}{dataUri}{match.Groups[3].Value}";
            }
            catch (Exception)
            {
                return match.Value;
            }
        });
    }

    private static bool TryGetImageMimeType(string path, out string mimeType)
    {
        mimeType = Path.GetExtension(path).ToLowerInvariant() switch
        {
            ".png" => "image/png",
            ".jpg" or ".jpeg" => "image/jpeg",
            ".gif" => "image/gif",
            ".webp" => "image/webp",
            ".bmp" => "image/bmp",
            _ => string.Empty
        };

        return mimeType.Length > 0;
    }

    [GeneratedRegex("(<img\\b[^>]*?\\bsrc=\")([^\"]+)(\"[^>]*>)", RegexOptions.IgnoreCase)]
    private static partial Regex ImageSourceRegex();
}
