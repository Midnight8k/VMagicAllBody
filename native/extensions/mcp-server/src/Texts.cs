// Copyright (c) 2026 Midnight8k
// SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;

// What the user reads, in the app's language: texts.json.
class Texts
{
    const string Name = "vmagicallbody"; // of the server, in the assistants
    readonly object texts, english;

    public Texts(string language)
    {
        object all = Json.Read(Mcp.Resource("texts.json"));
        english = Json.Get(all, "en");
        texts = Json.Get(all, language) ?? english;
    }

    public string this[string key] { get { return (string)(Json.Get(texts, key) ?? Json.Get(english, key)); } }

    static Dictionary<string, object> Page(string title, params object[] steps) { return Json.Object("title", title, "steps", steps); }

    static Dictionary<string, object> Step(string text, string code = null)
    {
        return code == null ? Json.Object("text", text) : Json.Object("text", text, "code", code);
    }

    // The window with the key and how to set it up. `bridge` is the program for assistants that start their
    // servers themselves.
    public Dictionary<string, object> Guide(string url, string key, string bridge)
    {
        string header = "Authorization: Bearer " + key;
        string claudeCode = "claude mcp add --transport http --scope user " + Name + " " + url + " --header \"" + header + "\"";
        // Goes after the first { of the settings file, so it ends with a comma.
        string claudeApp = string.Join("\n",
            "  \"mcpServers\": {",
            "    \"" + Name + "\": {",
            "      \"type\": \"http\",",
            "      \"url\": \"" + url + "\",",
            "      \"headers\": { \"Authorization\": \"Bearer " + key + "\" }",
            "    }",
            "  },");
        string desktop = string.Join("\n",
            "{",
            "  \"mcpServers\": {",
            "    \"" + Name + "\": {",
            "      \"command\": " + Json.Write(bridge) + ",",
            "      \"args\": [\"--stdio\"],",
            "      \"env\": {",
            "        \"VMAB_MCP_URL\": \"" + url + "\",",
            "        \"VMAB_MCP_KEY\": \"" + key + "\"",
            "      }",
            "    }",
            "  }",
            "}");
        string codex = string.Join("\n",
            "[mcp_servers." + Name + "]",
            "url = \"" + url + "\"",
            "http_headers = { \"Authorization\" = \"Bearer " + key + "\" }");
        return Json.Object("type", "guide", "title", this["title"], "intro", this["intro"], "secret", key, "pages", new object[] {
            Page("Claude Code",
                 Step(this["codeAdd"], claudeCode),
                 Step(this["codeCheck"]),
                 Step(this["codeAgain"], "claude mcp remove --scope user " + Name)),
            Page("Claude app: Code", // the texts name it too
                 Step(this["appOpen"], "notepad \"$env:USERPROFILE\\.claude.json\""),
                 Step(this["appAdd"], claudeApp),
                 Step(this["appCheck"]),
                 Step(this["appAgain"])),
            Page("Claude Desktop",
                 Step(this["desktopOpen"]),
                 Step(this["desktopAdd"], desktop),
                 Step(this["desktopRestart"])),
            Page("Codex",
                 Step(this["codexOpen"], "notepad \"$env:USERPROFILE\\.codex\\config.toml\""),
                 Step(this["codexAdd"], codex),
                 Step(this["codexRestart"])),
            Page(this["other"],
                 Step(this["otherUrl"], url),
                 Step(this["otherHeader"], header),
                 Step(this["otherStdio"], desktop)),
        });
    }
}
