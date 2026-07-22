using System.Collections.Concurrent;
using System.IO;
using System.Net;
using System.Net.Http;
using System.Text;
using System.Text.RegularExpressions;
using Markdig;

namespace InkstonePdf;

internal sealed partial class MarkdownDocumentRenderer
{
    private const int MaxImageBytes = 25 * 1024 * 1024;
    private const long MaxCacheBytes = 48L * 1024 * 1024;
    private static readonly TimeSpan ImageDownloadTimeout = TimeSpan.FromSeconds(15);
    private static readonly TimeSpan FailedImageRetryDelay = TimeSpan.FromMinutes(1);
    private static readonly HttpClient ImageClient = CreateImageClient();
    private static readonly SemaphoreSlim ImageDownloadSlots = new(4, 4);

    private readonly MarkdownPipeline _pipeline = new MarkdownPipelineBuilder()
        .UseAdvancedExtensions()
        .DisableHtml()
        .Build();
    private readonly ConcurrentDictionary<string, Lazy<Task<string?>>> _remoteImageRequests =
        new(StringComparer.Ordinal);
    private readonly Dictionary<string, RemoteImageCacheEntry> _remoteImageCache =
        new(StringComparer.Ordinal);
    private readonly Dictionary<string, DateTimeOffset> _failedRemoteImages =
        new(StringComparer.Ordinal);
    private readonly LinkedList<string> _remoteImageLru = new();
    private readonly object _cacheLock = new();
    private long _remoteImageCacheBytes;

    public async Task<string> RenderAsync(
        string markdown,
        string? sourcePath,
        CancellationToken cancellationToken = default)
    {
        var html = Markdown.ToHtml(markdown ?? string.Empty, _pipeline);
        return await EmbedImagesAsync(html, sourcePath, cancellationToken);
    }

    private async Task<string> EmbedImagesAsync(
        string html,
        string? sourcePath,
        CancellationToken cancellationToken)
    {
        var matches = ImageSourceRegex().Matches(html);
        if (matches.Count == 0)
        {
            return html;
        }

        var sources = matches
            .Select(match => WebUtility.HtmlDecode(match.Groups[2].Value))
            .Distinct(StringComparer.Ordinal)
            .ToArray();
        var replacementTasks = sources.ToDictionary(
            source => source,
            source => ResolveImageAsync(source, sourcePath, cancellationToken),
            StringComparer.Ordinal);

        await Task.WhenAll(replacementTasks.Values);

        var replacements = replacementTasks.ToDictionary(
            item => item.Key,
            item => item.Value.Result,
            StringComparer.Ordinal);

        return ImageSourceRegex().Replace(html, match =>
        {
            var source = WebUtility.HtmlDecode(match.Groups[2].Value);
            return replacements.TryGetValue(source, out var dataUri) && dataUri is not null
                ? $"{match.Groups[1].Value}{dataUri}{match.Groups[3].Value}"
                : match.Value;
        });
    }

    private async Task<string?> ResolveImageAsync(
        string source,
        string? sourcePath,
        CancellationToken cancellationToken)
    {
        if (string.IsNullOrWhiteSpace(source) || source.StartsWith("data:", StringComparison.OrdinalIgnoreCase))
        {
            return null;
        }

        try
        {
            if (source.StartsWith("//", StringComparison.Ordinal))
            {
                return Uri.TryCreate($"https:{source}", UriKind.Absolute, out var protocolRelativeUri)
                    ? await GetRemoteImageAsync(protocolRelativeUri, cancellationToken)
                    : null;
            }

            if (Uri.TryCreate(source, UriKind.Absolute, out var absoluteUri))
            {
                if (absoluteUri.IsFile)
                {
                    return await ReadLocalImageAsync(absoluteUri.LocalPath, cancellationToken);
                }

                if (absoluteUri.Scheme.Equals(Uri.UriSchemeHttp, StringComparison.OrdinalIgnoreCase) ||
                    absoluteUri.Scheme.Equals(Uri.UriSchemeHttps, StringComparison.OrdinalIgnoreCase))
                {
                    return await GetRemoteImageAsync(absoluteUri, cancellationToken);
                }

                return null;
            }

            var sourceDirectory = string.IsNullOrWhiteSpace(sourcePath)
                ? null
                : Path.GetDirectoryName(sourcePath);
            if (string.IsNullOrWhiteSpace(sourceDirectory))
            {
                return null;
            }

            var localSource = StripQueryAndFragment(source);
            var relativePath = Uri.UnescapeDataString(localSource)
                .Replace('/', Path.DirectorySeparatorChar);
            var imagePath = Path.GetFullPath(Path.Combine(sourceDirectory, relativePath));
            return await ReadLocalImageAsync(imagePath, cancellationToken);
        }
        catch (Exception) when (!cancellationToken.IsCancellationRequested)
        {
            return null;
        }
    }

    private static async Task<string?> ReadLocalImageAsync(
        string imagePath,
        CancellationToken cancellationToken)
    {
        var imageInfo = new FileInfo(imagePath);
        if (!imageInfo.Exists || imageInfo.Length <= 0 || imageInfo.Length > MaxImageBytes)
        {
            return null;
        }

        var bytes = await File.ReadAllBytesAsync(imagePath, cancellationToken);
        return BuildDataUri(bytes);
    }

    private async Task<string?> GetRemoteImageAsync(Uri uri, CancellationToken cancellationToken)
    {
        var cacheKey = uri.AbsoluteUri;
        if (TryGetCachedImage(cacheKey, out var cachedDataUri))
        {
            return cachedDataUri;
        }

        if (WasRecentlyFailed(cacheKey))
        {
            return null;
        }

        var pendingRequest = _remoteImageRequests.GetOrAdd(
            cacheKey,
            _ => new Lazy<Task<string?>>(
                () => DownloadRemoteImageAsync(uri),
                LazyThreadSafetyMode.ExecutionAndPublication));

        try
        {
            var dataUri = await pendingRequest.Value.WaitAsync(cancellationToken);
            if (dataUri is not null)
            {
                CacheImage(cacheKey, dataUri);
            }
            else
            {
                RememberFailedImage(cacheKey);
            }

            return dataUri;
        }
        finally
        {
            if (_remoteImageRequests.TryGetValue(cacheKey, out var currentRequest) &&
                ReferenceEquals(currentRequest, pendingRequest))
            {
                _remoteImageRequests.TryRemove(cacheKey, out _);
            }
        }
    }

    private static async Task<string?> DownloadRemoteImageAsync(Uri uri)
    {
        using var timeout = new CancellationTokenSource(ImageDownloadTimeout);
        var enteredDownloadSlot = false;

        try
        {
            await ImageDownloadSlots.WaitAsync(timeout.Token);
            enteredDownloadSlot = true;

            using var request = new HttpRequestMessage(HttpMethod.Get, uri);
            request.Headers.Accept.ParseAdd("image/avif,image/webp,image/apng,image/svg+xml,image/*,*/*;q=0.8");
            using var response = await ImageClient.SendAsync(
                request,
                HttpCompletionOption.ResponseHeadersRead,
                timeout.Token);

            if (!response.IsSuccessStatusCode || response.Content.Headers.ContentLength > MaxImageBytes)
            {
                return null;
            }

            await using var input = await response.Content.ReadAsStreamAsync(timeout.Token);
            var bytes = await ReadLimitedAsync(input, MaxImageBytes, timeout.Token);
            return bytes is null ? null : BuildDataUri(bytes);
        }
        catch (Exception) when (!timeout.IsCancellationRequested)
        {
            return null;
        }
        catch (OperationCanceledException)
        {
            return null;
        }
        finally
        {
            if (enteredDownloadSlot)
            {
                ImageDownloadSlots.Release();
            }
        }
    }

    private static async Task<byte[]?> ReadLimitedAsync(
        Stream input,
        int maximumBytes,
        CancellationToken cancellationToken)
    {
        using var output = new MemoryStream();
        var buffer = new byte[81_920];

        while (true)
        {
            var bytesRead = await input.ReadAsync(buffer, cancellationToken);
            if (bytesRead == 0)
            {
                return output.Length == 0 ? null : output.ToArray();
            }

            if (output.Length + bytesRead > maximumBytes)
            {
                return null;
            }

            await output.WriteAsync(buffer.AsMemory(0, bytesRead), cancellationToken);
        }
    }

    private static string? BuildDataUri(byte[] bytes)
    {
        return TryGetImageMimeType(bytes, out var mimeType)
            ? $"data:{mimeType};base64,{Convert.ToBase64String(bytes)}"
            : null;
    }

    private bool TryGetCachedImage(string key, out string dataUri)
    {
        lock (_cacheLock)
        {
            if (!_remoteImageCache.TryGetValue(key, out var entry))
            {
                dataUri = string.Empty;
                return false;
            }

            _remoteImageLru.Remove(entry.Node);
            _remoteImageLru.AddFirst(entry.Node);
            dataUri = entry.DataUri;
            return true;
        }
    }

    private void CacheImage(string key, string dataUri)
    {
        var estimatedBytes = (long)dataUri.Length * sizeof(char);
        if (estimatedBytes > MaxCacheBytes)
        {
            return;
        }

        lock (_cacheLock)
        {
            _failedRemoteImages.Remove(key);
            if (_remoteImageCache.TryGetValue(key, out var existingEntry))
            {
                _remoteImageLru.Remove(existingEntry.Node);
                _remoteImageCacheBytes -= existingEntry.EstimatedBytes;
            }

            var node = _remoteImageLru.AddFirst(key);
            _remoteImageCache[key] = new RemoteImageCacheEntry(dataUri, estimatedBytes, node);
            _remoteImageCacheBytes += estimatedBytes;

            while (_remoteImageCacheBytes > MaxCacheBytes && _remoteImageLru.Last is not null)
            {
                var oldestKey = _remoteImageLru.Last.Value;
                _remoteImageLru.RemoveLast();
                if (_remoteImageCache.Remove(oldestKey, out var oldestEntry))
                {
                    _remoteImageCacheBytes -= oldestEntry.EstimatedBytes;
                }
            }
        }
    }

    private bool WasRecentlyFailed(string key)
    {
        lock (_cacheLock)
        {
            if (!_failedRemoteImages.TryGetValue(key, out var retryAfter))
            {
                return false;
            }

            if (retryAfter > DateTimeOffset.UtcNow)
            {
                return true;
            }

            _failedRemoteImages.Remove(key);
            return false;
        }
    }

    private void RememberFailedImage(string key)
    {
        lock (_cacheLock)
        {
            if (_failedRemoteImages.Count >= 128)
            {
                var now = DateTimeOffset.UtcNow;
                foreach (var expiredKey in _failedRemoteImages
                             .Where(item => item.Value <= now)
                             .Select(item => item.Key)
                             .ToArray())
                {
                    _failedRemoteImages.Remove(expiredKey);
                }

                if (_failedRemoteImages.Count >= 128)
                {
                    _failedRemoteImages.Remove(_failedRemoteImages.Keys.First());
                }
            }

            _failedRemoteImages[key] = DateTimeOffset.UtcNow + FailedImageRetryDelay;
        }
    }

    private static bool TryGetImageMimeType(ReadOnlySpan<byte> bytes, out string mimeType)
    {
        if (bytes.Length >= 8 &&
            bytes[..8].SequenceEqual(new byte[] { 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A }))
        {
            mimeType = "image/png";
            return true;
        }

        if (bytes.Length >= 3 && bytes[0] == 0xFF && bytes[1] == 0xD8 && bytes[2] == 0xFF)
        {
            mimeType = "image/jpeg";
            return true;
        }

        if (bytes.Length >= 6 &&
            (bytes[..6].SequenceEqual("GIF87a"u8) || bytes[..6].SequenceEqual("GIF89a"u8)))
        {
            mimeType = "image/gif";
            return true;
        }

        if (bytes.Length >= 12 && bytes[..4].SequenceEqual("RIFF"u8) && bytes.Slice(8, 4).SequenceEqual("WEBP"u8))
        {
            mimeType = "image/webp";
            return true;
        }

        if (bytes.Length >= 2 && bytes[0] == (byte)'B' && bytes[1] == (byte)'M')
        {
            mimeType = "image/bmp";
            return true;
        }

        if (bytes.Length >= 4 && bytes[..4].SequenceEqual(new byte[] { 0x00, 0x00, 0x01, 0x00 }))
        {
            mimeType = "image/x-icon";
            return true;
        }

        if (bytes.Length >= 12 && bytes.Slice(4, 4).SequenceEqual("ftyp"u8) &&
            (bytes.Slice(8, 4).SequenceEqual("avif"u8) || bytes.Slice(8, 4).SequenceEqual("avis"u8)))
        {
            mimeType = "image/avif";
            return true;
        }

        var prefixLength = Math.Min(bytes.Length, 4096);
        var prefix = Encoding.UTF8.GetString(bytes[..prefixLength]).TrimStart('\uFEFF', ' ', '\t', '\r', '\n');
        if (prefix.StartsWith("<svg", StringComparison.OrdinalIgnoreCase) ||
            (prefix.StartsWith("<?xml", StringComparison.OrdinalIgnoreCase) &&
             prefix.Contains("<svg", StringComparison.OrdinalIgnoreCase)))
        {
            mimeType = "image/svg+xml";
            return true;
        }

        mimeType = string.Empty;
        return false;
    }

    private static string StripQueryAndFragment(string source)
    {
        var end = source.Length;
        var queryIndex = source.IndexOf('?');
        var fragmentIndex = source.IndexOf('#');

        if (queryIndex >= 0)
        {
            end = Math.Min(end, queryIndex);
        }

        if (fragmentIndex >= 0)
        {
            end = Math.Min(end, fragmentIndex);
        }

        return source[..end];
    }

    private static HttpClient CreateImageClient()
    {
        var handler = new SocketsHttpHandler
        {
            AllowAutoRedirect = true,
            AutomaticDecompression = DecompressionMethods.All,
            ConnectTimeout = TimeSpan.FromSeconds(8),
            MaxAutomaticRedirections = 5
        };
        var client = new HttpClient(handler)
        {
            Timeout = Timeout.InfiniteTimeSpan
        };
        client.DefaultRequestHeaders.UserAgent.ParseAdd("InkstonePdf/1.0");
        return client;
    }

    private sealed record RemoteImageCacheEntry(
        string DataUri,
        long EstimatedBytes,
        LinkedListNode<string> Node);

    [GeneratedRegex("(<img\\b[^>]*?\\bsrc=\")([^\"]+)(\"[^>]*>)", RegexOptions.IgnoreCase)]
    private static partial Regex ImageSourceRegex();
}
