// Copyright (c) 2026 Midnight8k
// SPDX-License-Identifier: MIT
using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Net.WebSockets;
using System.Text;
using System.Threading;
using System.Web.Script.Serialization;

// A tool could not do what it was asked. The message is for the AI, so it says what to do about it.
class ToolProblem : Exception
{
    public ToolProblem(string message) : base(message) { }
}

static class Json
{
    // One each time: JavaScriptSerializer is not safe to share between threads.
    static JavaScriptSerializer New() { return new JavaScriptSerializer { MaxJsonLength = int.MaxValue, RecursionLimit = 64 }; }

    public static string Write(object value) { return New().Serialize(value); }

    // Objects become Dictionary<string, object> and lists object[]. Throws ArgumentException or
    // InvalidOperationException if it is not JSON.
    public static object Read(string text) { return New().DeserializeObject(text); }

    public static Dictionary<string, object> Object(params object[] keysAndValues)
    {
        var result = new Dictionary<string, object>();
        for (int i = 0; i < keysAndValues.Length; i += 2)
            result[(string)keysAndValues[i]] = keysAndValues[i + 1];
        return result;
    }

    public static object Get(object container, string key)
    {
        var dictionary = container as IDictionary<string, object>;
        object value;
        return dictionary != null && dictionary.TryGetValue(key, out value) ? value : null;
    }

    public static bool IsNumber(object value) { return value is int || value is long || value is decimal || value is double; }
}

// The app's WebSocket channel for extensions; PROTOCOL.md describes the messages.
class AppChannel : IDisposable
{
    const int AnswerMilliseconds = 30000; // opening a large avatar takes a few seconds

    class Waiting
    {
        public readonly ManualResetEventSlim Done = new ManualResetEventSlim();
        public Dictionary<string, object> Answer;
    }

    readonly ClientWebSocket socket = new ClientWebSocket();
    readonly object sending = new object();
    readonly Dictionary<int, Waiting> waiting = new Dictionary<int, Waiting>(); // also the lock for the fields below
    readonly byte[] buffer = new byte[65536];
    int lastId;
    bool closed;

    // Messages that are not answers, on the thread that calls Listen().
    public event Action<string, Dictionary<string, object>> Told = delegate { };

    // Says hello and returns the app's "welcome".
    public Dictionary<string, object> Connect(string url, string token)
    {
        socket.Options.Proxy = null;
        socket.ConnectAsync(new Uri(url), CancellationToken.None).GetAwaiter().GetResult();
        Send(Json.Object("type", "hello", "api", 1, "token", token));
        Dictionary<string, object> welcome = Receive();
        if (welcome == null || (string)welcome["type"] != "welcome")
            throw new InvalidOperationException("the app refused the connection: " + (welcome == null ? "closed" : Json.Get(welcome, "message")));
        return welcome;
    }

    public void Send(Dictionary<string, object> message)
    {
        var bytes = new ArraySegment<byte>(Encoding.UTF8.GetBytes(Json.Write(message)));
        lock (sending) // a socket sends one message at a time
            socket.SendAsync(bytes, WebSocketMessageType.Text, true, CancellationToken.None).GetAwaiter().GetResult();
    }

    // Sends a message and waits for its answer. Throws ToolProblem if the app refuses it.
    public Dictionary<string, object> Ask(Dictionary<string, object> message)
    {
        var mine = new Waiting();
        int id;
        lock (waiting)
        {
            if (closed)
                throw new ToolProblem("VMagic All Body is closing.");
            id = ++lastId;
            waiting[id] = mine;
        }
        try
        {
            message["id"] = id;
            try { Send(message); }
            catch (WebSocketException) { throw new ToolProblem("VMagic All Body is closing."); }
            catch (InvalidOperationException) { throw new ToolProblem("VMagic All Body is closing."); }
            if (!mine.Done.Wait(AnswerMilliseconds))
                throw new ToolProblem("VMagic All Body did not answer in time. It may be waiting for the user, or still working on it.");
        }
        finally
        {
            lock (waiting)
                waiting.Remove(id);
        }
        if (mine.Answer == null)
            throw new ToolProblem("VMagic All Body closed.");
        if ((string)mine.Answer["type"] == "error")
            throw new ToolProblem("VMagic All Body says: " + Json.Get(mine.Answer, "message"));
        return mine.Answer;
    }

    // Something from the "requests" table of PROTOCOL.md.
    public Dictionary<string, object> Request(string name, Dictionary<string, object> arguments)
    {
        return (Dictionary<string, object>)Ask(Json.Object("type", "request", "name", name, "arguments", arguments))["result"];
    }

    // Reads messages until the app closes the connection or wants this program to exit.
    public void Listen()
    {
        try
        {
            Dictionary<string, object> message;
            while ((message = Receive()) != null)
            {
                string type = Json.Get(message, "type") as string;
                if (type == "shutdown")
                    return;
                object id = Json.Get(message, "id");
                Waiting mine = null;
                if (id is int)
                    lock (waiting)
                        waiting.TryGetValue((int)id, out mine);
                if (mine != null)
                {
                    mine.Answer = message;
                    mine.Done.Set();
                }
                else if (id == null)
                {
                    Told(type, message);
                }
            }
        }
        finally
        {
            lock (waiting)
            {
                closed = true;
                foreach (Waiting other in waiting.Values)
                    other.Done.Set();
            }
        }
    }

    // The next message, or null when the app closed the connection. Also answers the app's pings.
    Dictionary<string, object> Receive()
    {
        using (var text = new MemoryStream())
        {
            WebSocketReceiveResult part;
            do
            {
                part = socket.ReceiveAsync(new ArraySegment<byte>(buffer), CancellationToken.None).GetAwaiter().GetResult();
                if (part.MessageType == WebSocketMessageType.Close)
                    return null;
                text.Write(buffer, 0, part.Count);
            } while (!part.EndOfMessage);
            return (Dictionary<string, object>)Json.Read(Encoding.UTF8.GetString(text.GetBuffer(), 0, (int)text.Length));
        }
    }

    public void Dispose() { socket.Dispose(); }
}
