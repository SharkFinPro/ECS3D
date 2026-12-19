using System.Text.Json;
using System.Text.Json.Nodes;

namespace ECS3DLauncher.Services;

// Duplicate property names are an error, so a document means one thing to every reader of it.
public static class StrictJson
{
    private static readonly JsonDocumentOptions Options = new() { AllowDuplicateProperties = false };

    public static JsonNode? Parse(string json) => JsonNode.Parse(json, documentOptions: Options);
}