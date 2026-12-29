// Copyright (c) 2026 Midnight8k
// SPDX-License-Identifier: MIT
//
// AI control: an MCP server through which Claude, Codex and other AI assistants use VMagic All Body.
//
// The app starts this program like any other extension. It then listens on 127.0.0.1 for programs that have
// the key. "--stdio" is for assistants that start their servers themselves, such as the Claude app: it passes
// what they ask on to the copy that the app started.
//
// Written for the C# compiler and .NET Framework that come with Windows, so it needs nothing else: build.ps1.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Sockets;
using System.Net.WebSockets;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using Microsoft.Win32.SafeHandles;

[assembly: AssemblyTitle("AI control")]
[assembly: AssemblyProduct("AI control for VMagic All Body")]
[assembly: AssemblyCopyright("Copyright (c) 2026 Midnight8k, MIT license")]
[assembly: AssemblyVersion("1.0.1.0")]

// The key that lets a program in. The app's settings are not secret, so it is kept here instead, encrypted for
// this Windows user.
class KeyStore
{
    const int KeyBytes = 32;
    readonly string file;
    volatile string key;

    public KeyStore(string folder)
    {
        Directory.CreateDirectory(folder);
        file = Path.Combine(folder, "key.bin");
        try { key = Encoding.ASCII.GetString(ProtectedData.Unprotect(File.ReadAllBytes(file), null, DataProtectionScope.CurrentUser)); }
        catch (IOException) { } // none yet
        catch (CryptographicException) { Console.WriteLine("The saved key cannot be read, for example because it is from another PC."); }
    }

    public string Current { get { return key; } }

    public void Generate()
    {
        var random = new byte[KeyBytes];
        using (RandomNumberGenerator generator = RandomNumberGenerator.Create())
            generator.GetBytes(random);
        string next = "vmab_" + string.Concat(random.Select(b => b.ToString("x2")));
        File.WriteAllBytes(file, ProtectedData.Protect(Encoding.ASCII.GetBytes(next), null, DataProtectionScope.CurrentUser));
        key = next;
    }
}

// The program as an extension of the app.
class Extension : IDisposable
{
    const int RetryMilliseconds = 2000;

    readonly AppChannel app;
    readonly KeyStore keys;
    readonly Texts texts;
    readonly string bridge; // the program for "--stdio"
    readonly Tools tools;
    readonly McpEndpoint endpoint;
    readonly Timer retry;
    readonly object serving = new object(); // guards the two below
    HttpServer server;
    int port;

    public Extension(AppChannel app, Dictionary<string, object> welcome, string dataFolder)
    {
        this.app = app;
        keys = new KeyStore(dataFolder);
        texts = new Texts((string)welcome["language"]);
        bridge = CopyBridge(dataFolder);
        tools = new Tools(app, welcome);
        endpoint = new McpEndpoint(new Mcp(tools.Call), () => keys.Current);
        retry = new Timer(delegate { Open(); });
        app.Told += OnTold;
        port = Port(welcome["settings"]);
        Open();
    }

    static int Port(object settings) { return Convert.ToInt32(Json.Get(settings, "port")); }

    // The Claude app keeps this program open for as long as it runs. From the extension's own folder, that would
    // stop the app from updating or removing the extension.
    static string CopyBridge(string folder)
    {
        string source = Assembly.GetExecutingAssembly().Location, target = Path.Combine(folder, "vmab_mcp.exe");
        foreach (string old in Directory.GetFiles(folder, "vmab_mcp-old-*.exe"))
        {
            try { File.Delete(old); }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { } // still in use
        }
        try
        {
            if (File.Exists(target) && File.ReadAllBytes(source).SequenceEqual(File.ReadAllBytes(target)))
                return target;
            if (File.Exists(target)) // a program that runs can be renamed but not replaced
                File.Move(target, Path.Combine(folder, "vmab_mcp-old-" + Guid.NewGuid().ToString("N") + ".exe"));
            File.Copy(source, target);
        }
        catch (IOException error) { Console.WriteLine("The program for the Claude app was not updated: " + error.Message); }
        catch (UnauthorizedAccessException error) { Console.WriteLine("The program for the Claude app was not updated: " + error.Message); }
        return target;
    }

    // Starts listening. If the port is taken, perhaps by the last copy that is still closing, tries again later.
    void Open()
    {
        lock (serving)
        {
            if (server == null)
            {
                try { server = new HttpServer(port, endpoint.Answer); }
                catch (SocketException error)
                {
                    Console.WriteLine("Cannot listen on port " + port + ": " + error.Message);
                    retry.Change(RetryMilliseconds, Timeout.Infinite);
                }
            }
            Report();
        }
    }

    void Report()
    {
        string level = server == null ? "error" : keys.Current == null ? "warning" : "ok";
        string text = server == null ? texts["portTaken"] : keys.Current == null ? texts["noKey"] : texts["ready"];
        Tell(Json.Object("type", "status", "level", level, "text", string.Format(CultureInfo.InvariantCulture, text, port)));
    }

    void Tell(Dictionary<string, object> message)
    {
        try { app.Send(message); }
        catch (WebSocketException) { } // the app is gone, and the program ends
        catch (InvalidOperationException) { }
    }

    void OnTold(string type, Dictionary<string, object> message)
    {
        switch (type)
        {
            case "error":
                Console.WriteLine("The app says: " + Json.Get(message, "message"));
                break;
            case "settings":
                int wanted = Port(message["settings"]);
                lock (serving)
                {
                    if (wanted == port)
                        break;
                    port = wanted;
                    if (server != null)
                        server.Dispose();
                    server = null;
                }
                Open();
                break;
            case "action":
                string button = Json.Get(message, "key") as string;
                try
                {
                    if (button == "generateKey" || keys.Current == null)
                        keys.Generate();
                }
                catch (IOException error)
                {
                    Console.WriteLine("The key could not be saved: " + error.Message);
                    break;
                }
                lock (serving)
                    Report();
                Tell(texts.Guide("http://127.0.0.1:" + port + McpEndpoint.Path, keys.Current, bridge));
                break;
        }
    }

    public void Dispose()
    {
        retry.Dispose();
        lock (serving)
        {
            if (server != null)
                server.Dispose();
        }
        tools.Dispose();
    }
}

// "--stdio": MCP on standard input and output. It answers what it can by itself, so that an assistant which
// was started before the app still learns about the tools.
class Bridge
{
    const int AnswerMilliseconds = 60000;
    readonly string url, key;
    readonly TextWriter output;

    public Bridge(string url, string key, TextWriter output) { this.url = url; this.key = key; this.output = output; }

    public void Run(TextReader input)
    {
        ServicePointManager.Expect100Continue = false;
        ServicePointManager.DefaultConnectionLimit = 16;
        var mcp = new Mcp(Call);
        using (var open = new CountdownEvent(1))
        {
            string line;
            while ((line = input.ReadLine()) != null)
            {
                if (line.Trim().Length == 0)
                    continue;
                string message = line;
                open.AddCount();
                ThreadPool.QueueUserWorkItem(delegate
                {
                    try { Write(mcp.Handle(message, null).Message); }
                    finally { open.Signal(); }
                });
            }
            open.Signal();
            open.Wait(AnswerMilliseconds);
        }
    }

    void Write(Dictionary<string, object> message)
    {
        if (message == null)
            return;
        lock (output)
        {
            output.Write(Json.Write(message) + "\n");
            output.Flush();
        }
    }

    Dictionary<string, object> Call(string name, Dictionary<string, object> arguments)
    {
        var request = (HttpWebRequest)WebRequest.Create(url);
        request.Method = "POST";
        request.Proxy = null;
        request.Timeout = request.ReadWriteTimeout = AnswerMilliseconds;
        request.ContentType = "application/json";
        request.Accept = "application/json, text/event-stream";
        request.Headers["Authorization"] = "Bearer " + key;
        byte[] body = Encoding.UTF8.GetBytes(Json.Write(Json.Object("jsonrpc", "2.0", "id", 1, "method", "tools/call",
                                                                    "params", Json.Object("name", name, "arguments", arguments))));
        try
        {
            using (Stream stream = request.GetRequestStream())
                stream.Write(body, 0, body.Length);
            using (WebResponse response = request.GetResponse())
            using (var reader = new StreamReader(response.GetResponseStream(), Encoding.UTF8))
            {
                object answer = Json.Read(reader.ReadToEnd());
                return Json.Get(answer, "result") as Dictionary<string, object>
                       ?? Mcp.Text("VMagic All Body says: " + Json.Get(Json.Get(answer, "error"), "message"), true);
            }
        }
        catch (WebException error)
        {
            var response = error.Response as HttpWebResponse;
            if (response != null && response.StatusCode == HttpStatusCode.Unauthorized)
                return Mcp.Text("The key is no longer valid. Ask the user to open Extensions > AI control > Details in VMagic All Body, press \"Show setup instructions\" and set it up again.", true);
            if (error.Status == WebExceptionStatus.Timeout)
                return Mcp.Text("VMagic All Body did not answer in time.", true);
            return Mcp.Text("VMagic All Body is not running, or its AI control extension is off. Ask the user to start it, then try again.", true);
        }
    }
}

static class Program
{
    const int StandardInput = -10;
    const int InputBytes = 4096;

    [DllImport("kernel32.dll")]
    static extern IntPtr GetStdHandle(int which);

    // Not Console.OpenStandardInput(): on some kinds of pipe, such as those of Qt programs, that one never
    // notices what arrives while it waits.
    static Stream Input()
    {
        return new FileStream(new SafeFileHandle(GetStdHandle(StandardInput), false), FileAccess.Read, InputBytes);
    }

    static int Main(string[] arguments)
    {
        var utf8 = new UTF8Encoding(false);
        CultureInfo.DefaultThreadCurrentCulture = Thread.CurrentThread.CurrentCulture = CultureInfo.InvariantCulture;
        if (arguments.Contains("--stdio"))
        {
            string address = Environment.GetEnvironmentVariable("VMAB_MCP_URL"), key = Environment.GetEnvironmentVariable("VMAB_MCP_KEY");
            Uri uri;
            if (string.IsNullOrEmpty(key) || !Uri.TryCreate(address, UriKind.Absolute, out uri) || uri.Scheme != "http" || !uri.IsLoopback)
            {
                Console.Error.WriteLine("Set VMAB_MCP_URL and VMAB_MCP_KEY as in the setup instructions of the AI control extension.");
                return 1;
            }
            using (var input = new StreamReader(Input(), utf8))
            using (var output = new StreamWriter(Console.OpenStandardOutput(), utf8))
                new Bridge(address, key, output).Run(input);
            return 0;
        }

        Console.OutputEncoding = utf8;
        string url = Environment.GetEnvironmentVariable("VMAB_EXTENSION_URL"), token = Environment.GetEnvironmentVariable("VMAB_EXTENSION_TOKEN");
        string data = Environment.GetEnvironmentVariable("VMAB_EXTENSION_DATA");
        if (string.IsNullOrEmpty(url) || string.IsNullOrEmpty(token) || string.IsNullOrEmpty(data))
        {
            Console.WriteLine("This is an extension: VMagic All Body starts it.");
            return 1;
        }
        using (var app = new AppChannel())
        {
            try
            {
                Dictionary<string, object> welcome = app.Connect(url, token);
                using (new Extension(app, welcome, data))
                    app.Listen();
                return 0;
            }
            catch (WebSocketException error) // the app is gone
            {
                Console.WriteLine("The connection ended: " + error.Message);
                return 0;
            }
            catch (InvalidOperationException error)
            {
                Console.WriteLine(error.Message);
                return 1;
            }
        }
    }
}
