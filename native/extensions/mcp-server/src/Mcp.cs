// Copyright (c) 2026 Midnight8k
// SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;

// The Model Context Protocol, https://modelcontextprotocol.io. Version 2026-07-28 sends everything with each
// request; earlier ones begin with "initialize". This speaks both, and keeps nothing between requests.
class Mcp
{
    public const string Modern = "2026-07-28";
    static readonly string[] Earlier = { "2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05" };
    const string MetaVersion = "io.modelcontextprotocol/protocolVersion";
    const string MetaCapabilities = "io.modelcontextprotocol/clientCapabilities";
    const string MetaServer = "io.modelcontextprotocol/serverInfo";
    const int CacheMilliseconds = 3600000; // the tools change only with the program

    const int ParseError = -32700, InvalidRequest = -32600, MethodNotFound = -32601, InvalidParams = -32602;
    const int HeaderMismatch = -32020, UnsupportedVersion = -32022;

    readonly object[] tools;
    readonly string instructions;
    readonly Func<string, Dictionary<string, object>, Dictionary<string, object>> call;

    // An answer to one message. `Message` is null for a notification, which gets none.
    public class Answer
    {
        public int Status = 200; // for HTTP
        public Dictionary<string, object> Message;
    }

    class Refusal : Exception
    {
        public readonly int Code, Status;
        public readonly object Details;
        public Refusal(int code, string message, int status = 400, object details = null) : base(message) { Code = code; Status = status; Details = details; }
    }

    // `call` runs a tool by name and returns its result: "content", and "isError" if it failed.
    public Mcp(Func<string, Dictionary<string, object>, Dictionary<string, object>> call)
    {
        this.call = call;
        var file = (Dictionary<string, object>)Json.Read(Resource("tools.json"));
        tools = (object[])Filled(file["tools"], file["shared"]);
        instructions = string.Join("\n", ((object[])file["instructions"]).Cast<string>());
    }

    // tools.json says {"use": "bones"} for a schema that several tools share. "$ref" would do the same, but not
    // every client understands it.
    static object Filled(object value, object shared)
    {
        var list = value as object[];
        if (list != null)
            return list.Select(item => Filled(item, shared)).ToArray();
        var members = value as Dictionary<string, object>;
        if (members == null)
            return value;
        var use = Json.Get(members, "use") as string;
        return use != null ? Json.Get(shared, use) : members.ToDictionary(member => member.Key, member => Filled(member.Value, shared));
    }

    public static string Resource(string name)
    {
        using (var reader = new StreamReader(Assembly.GetExecutingAssembly().GetManifestResourceStream(name), Encoding.UTF8))
            return reader.ReadToEnd();
    }

    static Dictionary<string, object> ServerInfo()
    {
        return Json.Object("name", "vmagicallbody", "title", "VMagic All Body", "version", Assembly.GetExecutingAssembly().GetName().Version.ToString(3));
    }

    public static Dictionary<string, object> Text(string text, bool isError = false)
    {
        var result = Json.Object("content", new object[] { Json.Object("type", "text", "text", text) });
        if (isError)
            result["isError"] = true;
        return result;
    }

    // `header` looks up a header of the HTTP request; it is null for other transports.
    public Answer Handle(string text, Func<string, string> header)
    {
        object id = null;
        bool modern = false;
        try
        {
            object parsed;
            try { parsed = Json.Read(text); }
            catch (ArgumentException) { throw new Refusal(ParseError, "This is not JSON."); }
            catch (InvalidOperationException) { throw new Refusal(ParseError, "This is not JSON."); }
            var message = parsed as Dictionary<string, object>;
            string method = Json.Get(message, "method") as string;
            if (message == null || Json.Get(message, "jsonrpc") as string != "2.0")
                throw new Refusal(InvalidRequest, "Send one JSON-RPC 2.0 message at a time.");
            id = Json.Get(message, "id");
            if (id != null && !(id is string) && !Json.IsNumber(id))
            {
                id = null;
                throw new Refusal(InvalidRequest, "\"id\" must be a text or a number.");
            }
            if (method == null && (message.ContainsKey("result") || message.ContainsKey("error")))
                return new Answer { Status = 202 }; // an answer to nothing that was asked
            if (method == null)
                throw new Refusal(InvalidRequest, "\"method\" is missing.");
            if (!message.ContainsKey("id"))
                return new Answer { Status = 202 }; // no notification changes anything here

            object given = Json.Get(message, "params");
            var parameters = given as Dictionary<string, object> ?? new Dictionary<string, object>();
            if (given != null && !(given is Dictionary<string, object>))
                throw new Refusal(InvalidParams, "\"params\" must be an object.");
            modern = IsModern(method, parameters, header);
            Dictionary<string, object> result = Run(method, parameters, modern);
            if (modern)
            {
                result["resultType"] = "complete";
                result["_meta"] = Json.Object(MetaServer, ServerInfo());
            }
            return new Answer { Message = Json.Object("jsonrpc", "2.0", "id", id, "result", result) };
        }
        catch (Refusal refusal)
        {
            var error = Json.Object("code", refusal.Code, "message", refusal.Message);
            if (refusal.Details != null)
                error["data"] = refusal.Details;
            // Earlier versions report an error in a request that arrived well as a success of HTTP.
            bool fine = !modern && id != null && refusal.Status != 400;
            return new Answer { Status = fine ? 200 : refusal.Status, Message = Json.Object("jsonrpc", "2.0", "id", id, "error", error) };
        }
    }

    static object Supported(string requested)
    {
        return Json.Object("supported", new[] { Modern }.Concat(Earlier).ToArray(), "requested", requested);
    }

    // Checks which version of the protocol the request follows.
    static bool IsModern(string method, Dictionary<string, object> parameters, Func<string, string> header)
    {
        object meta = Json.Get(parameters, "_meta");
        string version = Json.Get(meta, MetaVersion) as string;
        string named = header == null ? null : header("MCP-Protocol-Version");
        if (version == null)
        {
            if (named == Modern)
                throw new Refusal(InvalidParams, "\"_meta\" needs \"" + MetaVersion + "\".");
            if (named != null && method != "initialize" && !Earlier.Contains(named))
                throw new Refusal(UnsupportedVersion, "Unsupported protocol version", 400, Supported(named));
            return false;
        }
        if (header != null && named != version)
            throw new Refusal(HeaderMismatch, "The header MCP-Protocol-Version must say the same as \"_meta\".");
        if (version != Modern)
            throw new Refusal(UnsupportedVersion, "Unsupported protocol version", 400, Supported(version));
        if (!(Json.Get(meta, MetaCapabilities) is Dictionary<string, object>))
            throw new Refusal(InvalidParams, "\"_meta\" needs \"" + MetaCapabilities + "\".");
        if (header != null && header("Mcp-Method") != method)
            throw new Refusal(HeaderMismatch, "The header Mcp-Method must name the method.");
        if (header != null && method == "tools/call" && header("Mcp-Name") != Json.Get(parameters, "name") as string)
            throw new Refusal(HeaderMismatch, "The header Mcp-Name must name the tool.");
        return true;
    }

    Dictionary<string, object> Run(string method, Dictionary<string, object> parameters, bool modern)
    {
        var capabilities = Json.Object("tools", Json.Object());
        switch (method)
        {
            case "server/discover":
                if (!modern)
                    break;
                return Cached(Json.Object("supportedVersions", new[] { Modern }.Concat(Earlier).ToArray(), "capabilities", capabilities, "instructions", instructions));
            case "initialize":
                if (modern)
                    break;
                string wanted = Json.Get(parameters, "protocolVersion") as string;
                return Json.Object("protocolVersion", Earlier.Contains(wanted) ? wanted : Earlier[0], "capabilities", capabilities,
                                   "serverInfo", ServerInfo(), "instructions", instructions);
            case "ping":
                if (modern)
                    break;
                return Json.Object();
            case "tools/list":
                Dictionary<string, object> list = Json.Object("tools", tools);
                return modern ? Cached(list) : list;
            case "tools/call":
                string name = Json.Get(parameters, "name") as string;
                if (!tools.Any(tool => (string)Json.Get(tool, "name") == name))
                    throw new Refusal(InvalidParams, "There is no tool \"" + name + "\".", modern ? 400 : 200);
                object arguments = Json.Get(parameters, "arguments");
                if (arguments != null && !(arguments is Dictionary<string, object>))
                    throw new Refusal(InvalidParams, "\"arguments\" must be an object.", modern ? 400 : 200);
                return call(name, arguments as Dictionary<string, object> ?? new Dictionary<string, object>());
        }
        throw new Refusal(MethodNotFound, "There is no method \"" + method + "\" here.", 404);
    }

    static Dictionary<string, object> Cached(Dictionary<string, object> result)
    {
        result["ttlMs"] = CacheMilliseconds;
        result["cacheScope"] = "public";
        return result;
    }
}

// MCP over HTTP: who may come in, and what the answers look like.
class McpEndpoint
{
    public const string Path = "/mcp";
    readonly Mcp mcp;
    readonly Func<string> key;

    // `key` returns the key that is valid now, or null if there is none yet.
    public McpEndpoint(Mcp mcp, Func<string> key) { this.mcp = mcp; this.key = key; }

    public HttpAnswer Answer(HttpRequest request)
    {
        // Browsers name the page they come from; other programs do not. No web page gets in, with or without the
        // key. The second check stops a page whose name was made to point at this PC.
        string host = request.Header("Host") ?? "";
        int port = host.LastIndexOf(':');
        string name = port < 0 ? host : host.Substring(0, port);
        if (request.Header("Origin") != null || (name != "127.0.0.1" && !name.Equals("localhost", StringComparison.OrdinalIgnoreCase)))
            return new HttpAnswer(403);
        if (request.Path != Path)
            return new HttpAnswer(404);
        if (!KeyFits(request.Header("Authorization")))
        {
            var refused = new HttpAnswer(401, Json.Write(Json.Object("error", "The key is missing or wrong. In VMagic All Body, open Extensions > AI control > Details and press \"Show setup instructions\".")));
            refused.Headers["WWW-Authenticate"] = "Bearer";
            return refused;
        }
        if (request.Method != "POST")
        {
            var refused = new HttpAnswer(405);
            refused.Headers["Allow"] = "POST";
            return refused;
        }
        Mcp.Answer answer = mcp.Handle(request.Body, request.Header);
        return new HttpAnswer(answer.Status, answer.Message == null ? null : Json.Write(answer.Message));
    }

    bool KeyFits(string authorization)
    {
        const string Scheme = "Bearer ";
        string valid = key();
        if (valid == null || authorization == null || !authorization.StartsWith(Scheme, StringComparison.OrdinalIgnoreCase))
            return false;
        // Hashes take the same time to compare whatever was guessed right.
        using (SHA256 sha = SHA256.Create())
        {
            byte[] a = sha.ComputeHash(Encoding.UTF8.GetBytes(authorization.Substring(Scheme.Length).Trim()));
            byte[] b = sha.ComputeHash(Encoding.UTF8.GetBytes(valid));
            int different = 0;
            for (int i = 0; i < a.Length; ++i)
                different |= a[i] ^ b[i];
            return different == 0;
        }
    }
}
