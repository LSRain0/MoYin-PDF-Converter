using System.Text.Json;

namespace InkstonePdf;

internal static class AppMessage
{
    public static string? GetString(JsonElement root, string name)
    {
        return root.TryGetProperty(name, out var value) && value.ValueKind == JsonValueKind.String
            ? value.GetString()
            : null;
    }

    public static bool GetBoolean(JsonElement root, string name, bool fallback = false)
    {
        return root.TryGetProperty(name, out var value) &&
               (value.ValueKind == JsonValueKind.True || value.ValueKind == JsonValueKind.False)
            ? value.GetBoolean()
            : fallback;
    }

    public static int GetInt32(JsonElement root, string name, int fallback = 0)
    {
        return root.TryGetProperty(name, out var value) &&
               value.ValueKind == JsonValueKind.Number &&
               value.TryGetInt32(out var result)
            ? result
            : fallback;
    }
}
