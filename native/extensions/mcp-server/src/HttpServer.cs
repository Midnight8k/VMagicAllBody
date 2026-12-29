// Copyright (c) 2026 Midnight8k
// SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Threading;

class HttpRequest
{
    public string Method, Path, Body;
    public readonly Dictionary<string, string> Headers = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);

    public string Header(string name)
    {
        string value;
        return Headers.TryGetValue(name, out value) ? value : null;
    }
}

class HttpAnswer
{
    public int Status = 200;
    public string Json; // null: no content
    public readonly Dictionary<string, string> Headers = new Dictionary<string, string>();

    public HttpAnswer(int status, string json = null) { Status = status; Json = json; }
}

// The little of HTTP/1.1 that MCP needs, on 127.0.0.1 only. Windows' own HttpListener would listen on every
// network interface, and needs an administrator for some addresses.
class HttpServer : IDisposable
{
    const int MaxHeadBytes = 32 * 1024;
    const int MaxBodyBytes = 4 * 1024 * 1024;
    const int MaxConnections = 32;
    const int ReceiveMilliseconds = 120000; // a client keeps its connection for the next request
    const int SendMilliseconds = 30000;

    readonly TcpListener listener;
    readonly Func<HttpRequest, HttpAnswer> handler;
    readonly HashSet<TcpClient> clients = new HashSet<TcpClient>(); // also the lock for `stopped`
    bool stopped;

    // The client sent something that is not HTTP as understood here.
    class BadRequest : Exception
    {
        public readonly int Status;
        public BadRequest(int status) { Status = status; }
    }

    // Throws SocketException if the port is taken.
    public HttpServer(int port, Func<HttpRequest, HttpAnswer> handler)
    {
        this.handler = handler;
        listener = new TcpListener(IPAddress.Loopback, port) { ExclusiveAddressUse = true };
        listener.Start();
        new Thread(Accept) { IsBackground = true, Name = "http" }.Start();
    }

    void Accept()
    {
        while (true)
        {
            TcpClient client;
            try { client = listener.AcceptTcpClient(); }
            catch (SocketException) { if (IsStopped()) return; continue; }
            catch (ObjectDisposedException) { return; }
            catch (InvalidOperationException) { return; } // stopped between two clients
            bool welcome;
            lock (clients)
            {
                welcome = !stopped && clients.Count < MaxConnections;
                if (welcome)
                    clients.Add(client);
            }
            if (welcome)
                new Thread(() => Serve(client)) { IsBackground = true, Name = "http client" }.Start();
            else
                client.Close();
        }
    }

    bool IsStopped() { lock (clients) return stopped; }

    void Serve(TcpClient client)
    {
        try
        {
            client.NoDelay = true;
            client.ReceiveTimeout = ReceiveMilliseconds;
            client.SendTimeout = SendMilliseconds;
            using (NetworkStream network = client.GetStream())
            using (var stream = new BufferedStream(network))
            {
                bool more = true;
                while (more)
                {
                    HttpAnswer answer;
                    try
                    {
                        HttpRequest request = Read(stream, network);
                        if (request == null)
                            return;
                        more = !string.Equals(request.Header("Connection"), "close", StringComparison.OrdinalIgnoreCase);
                        answer = handler(request);
                    }
                    catch (BadRequest problem)
                    {
                        more = false; // where the next request starts is unknown
                        answer = new HttpAnswer(problem.Status);
                    }
                    Write(network, answer, more);
                }
            }
        }
        catch (IOException) { } // the client is gone, or was silent for too long
        catch (ObjectDisposedException) { }
        finally
        {
            lock (clients)
                clients.Remove(client);
            client.Close();
        }
    }

    static HttpRequest Read(Stream stream, Stream network)
    {
        int left = MaxHeadBytes;
        string first = ReadLine(stream, ref left);
        if (first == null)
            return null;
        string[] parts = first.Split(' ');
        if (parts.Length != 3 || !parts[2].StartsWith("HTTP/1.", StringComparison.Ordinal))
            throw new BadRequest(400);
        var request = new HttpRequest { Method = parts[0], Path = parts[1].Split('?')[0] };
        string line;
        while ((line = ReadLine(stream, ref left)) != "")
        {
            int colon = line == null ? -1 : line.IndexOf(':');
            if (colon < 1)
                throw new BadRequest(400);
            string name = line.Substring(0, colon);
            if (request.Headers.ContainsKey(name) && (Same(name, "Content-Length") || Same(name, "Transfer-Encoding") || Same(name, "Authorization")))
                throw new BadRequest(400); // two answers to one question
            request.Headers[name] = line.Substring(colon + 1).Trim();
        }
        if (Same(request.Header("Expect"), "100-continue"))
        {
            byte[] go = Encoding.ASCII.GetBytes("HTTP/1.1 100 Continue\r\n\r\n");
            network.Write(go, 0, go.Length);
        }
        request.Body = new UTF8Encoding(false).GetString(ReadBody(stream, request));
        return request;
    }

    static bool Same(string a, string b) { return string.Equals(a, b, StringComparison.OrdinalIgnoreCase); }

    static byte[] ReadBody(Stream stream, HttpRequest request)
    {
        string coding = request.Header("Transfer-Encoding"), length = request.Header("Content-Length");
        if (coding == null)
        {
            int size = 0;
            if (length != null && !int.TryParse(length, NumberStyles.None, CultureInfo.InvariantCulture, out size))
                throw new BadRequest(400);
            if (size > MaxBodyBytes)
                throw new BadRequest(413);
            return ReadExactly(stream, size);
        }
        if (!Same(coding, "chunked") || length != null)
            throw new BadRequest(400);
        using (var body = new MemoryStream())
        {
            while (true)
            {
                int left = 1024, size;
                string line = ReadLine(stream, ref left);
                if (line == null || !int.TryParse(line.Split(';')[0].Trim(), NumberStyles.AllowHexSpecifier, CultureInfo.InvariantCulture, out size) || size < 0)
                    throw new BadRequest(400);
                if (size > MaxBodyBytes - body.Length)
                    throw new BadRequest(413);
                if (size == 0)
                    break;
                body.Write(ReadExactly(stream, size), 0, size);
                if (ReadLine(stream, ref left) != "")
                    throw new BadRequest(400);
            }
            int rest = MaxHeadBytes; // headers after the last piece, which say nothing of interest here
            string trailer;
            while ((trailer = ReadLine(stream, ref rest)) != "")
            {
                if (trailer == null)
                    throw new BadRequest(400);
            }
            return body.ToArray();
        }
    }

    static byte[] ReadExactly(Stream stream, int size)
    {
        var bytes = new byte[size];
        for (int have = 0; have < size;)
        {
            int got = stream.Read(bytes, have, size - have);
            if (got == 0)
                throw new IOException("the client closed the connection");
            have += got;
        }
        return bytes;
    }

    // Up to the end of the line, or null at the end of the connection.
    static string ReadLine(Stream stream, ref int left)
    {
        var line = new StringBuilder();
        while (true)
        {
            int c = stream.ReadByte();
            if (c < 0)
                return null;
            if (--left < 0)
                throw new BadRequest(431);
            if (c == '\n')
                return line.Length > 0 && line[line.Length - 1] == '\r' ? line.ToString(0, line.Length - 1) : line.ToString();
            line.Append((char)c);
        }
    }

    static void Write(Stream stream, HttpAnswer answer, bool more)
    {
        byte[] body = answer.Json == null ? new byte[0] : Encoding.UTF8.GetBytes(answer.Json);
        var head = new StringBuilder("HTTP/1.1 " + answer.Status + " " + (HttpStatusCode)answer.Status + "\r\n");
        foreach (KeyValuePair<string, string> header in answer.Headers)
            head.Append(header.Key + ": " + header.Value + "\r\n");
        if (answer.Json != null)
            head.Append("Content-Type: application/json\r\n");
        head.Append("Cache-Control: no-store\r\nContent-Length: " + body.Length + "\r\nConnection: " + (more ? "keep-alive" : "close") + "\r\n\r\n");
        byte[] start = Encoding.ASCII.GetBytes(head.ToString());
        var whole = new byte[start.Length + body.Length];
        start.CopyTo(whole, 0);
        body.CopyTo(whole, start.Length);
        stream.Write(whole, 0, whole.Length);
    }

    public void Dispose()
    {
        List<TcpClient> open;
        lock (clients)
        {
            stopped = true;
            open = new List<TcpClient>(clients);
        }
        listener.Stop();
        foreach (TcpClient client in open)
            client.Close();
    }
}
