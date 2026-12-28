// Copyright (c) 2026 Midnight8k
// SPDX-License-Identifier: MIT
//
// Body Sway: in Seated mode the avatar's body follows the head, the way 2D VTuber models move.
//
// The waist bends one way and the chest bends most of the way back, so the body slides sideways while the
// shoulders stay nearly level, and it rises and drops with the head. The head keeps the direction the camera sees.
//
// Written for the C# compiler and .NET Framework that come with Windows, so it needs nothing else: build.ps1.
using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Net.WebSockets;
using System.Reflection;
using System.Text;
using System.Threading;
using System.Web.Script.Serialization;

[assembly: AssemblyTitle("Body Sway")]
[assembly: AssemblyProduct("Body Sway for VMagic All Body")]
[assembly: AssemblyCopyright("Copyright (c) 2026 Midnight8k, MIT license")]
[assembly: AssemblyVersion("1.1.0.0")]

// The app's axes: +X is the avatar's left, +Y up, +Z toward the camera.
struct Rotation
{
    public double X, Y, Z, W;

    public Rotation(double x, double y, double z, double w) { X = x; Y = y; Z = z; W = w; }

    public static Rotation AboutX(double degrees) { double h = degrees * Math.PI / 360; return new Rotation(Math.Sin(h), 0, 0, Math.Cos(h)); }
    public static Rotation AboutY(double degrees) { double h = degrees * Math.PI / 360; return new Rotation(0, Math.Sin(h), 0, Math.Cos(h)); }
    public static Rotation AboutZ(double degrees) { double h = degrees * Math.PI / 360; return new Rotation(0, 0, Math.Sin(h), Math.Cos(h)); }

    public Rotation Inverse { get { return new Rotation(-X, -Y, -Z, W); } }

    // `b` inside `a`.
    public static Rotation operator *(Rotation a, Rotation b)
    {
        return new Rotation(a.W * b.X + a.X * b.W + a.Y * b.Z - a.Z * b.Y,
                            a.W * b.Y - a.X * b.Z + a.Y * b.W + a.Z * b.X,
                            a.W * b.Z + a.X * b.Y - a.Y * b.X + a.Z * b.W,
                            a.W * b.W - a.X * b.X - a.Y * b.Y - a.Z * b.Z);
    }

    // The same rotation as a turn (+ is to the avatar's left), then a nod (+ is down), then a tilt (+ is toward
    // the avatar's right shoulder), in degrees.
    public void ToAngles(out double turn, out double nod, out double tilt)
    {
        double fx = 2 * (X * Z + W * Y), fy = 2 * (Y * Z - W * X), fz = 1 - 2 * (X * X + Y * Y); // where +Z goes
        turn = Math.Atan2(fx, fz) * 180 / Math.PI;
        nod = Math.Asin(Math.Max(-1, Math.Min(1, -fy))) * 180 / Math.PI;
        Rotation rest = (AboutY(turn) * AboutX(nod)).Inverse * this;
        tilt = 2 * Math.Atan2(rest.Z * Math.Sign(rest.W == 0 ? 1 : rest.W), Math.Abs(rest.W)) * 180 / Math.PI;
    }

    public double[] ToArray() { return new[] { X, Y, Z, W }; }
}

// Follows a goal softly: starts and stops without a jerk and never swings past it (a critically damped spring).
class Follower
{
    double value, speed;

    public double Follow(double goal, double quickness, double seconds)
    {
        double offset = value - goal;
        double push = speed + quickness * offset;
        double decay = Math.Exp(-quickness * seconds);
        value = goal + (offset + push * seconds) * decay;
        speed = (speed - quickness * push * seconds) * decay;
        return value;
    }
}

class BodySway
{
    // Measured in a recording of a 2D-style model: the chest goes about three quarters as far as the head, and
    // the whole body rises and drops with it. The hips take a part of the way and the bend of the waist the rest.
    const double HeadToHips = 0.35;
    const double HeadToWaist = 110;       // degrees the waist bends for each metre the head moves sideways
    const double HeadToHeight = 0.8;
    const double HeadTiltToWaist = 0.8;   // ...for each degree the head tilts
    const double HeadTurnToWaist = 0.2;   // ...and turns
    const double MaxWaist = 20;           // degrees, reached gradually, like the other limits
    const double MaxHips = 0.06;          // metres
    const double MaxHeight = 0.07;
    const double ChestBendsBack = 0.8;    // how much of the bend the chest undoes, which keeps the shoulders level
    const double HeadTurnToBody = 0.25;
    const double MaxTurn = 12;
    const double HeadNodToBody = 0.25;
    const double MaxNod = 8;
    const double StillDegrees = 0.6;      // smaller head movements are ignored, so the body rests when you do
    const double StillMetres = 0.003;
    const double SettleSeconds = 30;      // sit differently, and this becomes the new middle
    const double Quickest = 45, Softest = 5; // 1/s
    const double MaxStep = 0.1;           // seconds

    readonly Follower waist = new Follower(), turn = new Follower(), nod = new Follower(), hips = new Follower(), height = new Follower();
    double middleAcross, middleUp; // metres, where the head has been lately

    static double Limit(double value, double max) { return max * Math.Tanh(value / max); }

    static double Beyond(double value, double still) { return Math.Sign(value) * Math.Max(0, Math.Abs(value) - still); }

    static Rotation Bone(IDictionary bones, string name)
    {
        IList q = (IList)bones[name];
        return new Rotation(Convert.ToDouble(q[0]), Convert.ToDouble(q[1]), Convert.ToDouble(q[2]), Convert.ToDouble(q[3]));
    }

    static double Number(IDictionary settings, string key) { return Convert.ToDouble(settings[key]) / 100; }

    // Fills in setPose with what to add to the tracked pose.
    public void Move(IDictionary tracked, IDictionary settings, double seconds, Dictionary<string, object> setPose)
    {
        seconds = Math.Max(0, Math.Min(MaxStep, seconds));
        var bones = (IDictionary)tracked["bones"];
        Rotation spine = Bone(bones, "Spine"), chest = Bone(bones, "Chest"), neck = Bone(bones, "Neck");
        Rotation body = Bone(bones, "Hips") * spine * chest * Bone(bones, "UpperChest");

        // Without a face everything stays 0, and the body eases back to the middle.
        double headTurn = 0, headNod = 0, headTilt = 0, across = 0, up = 0;
        if ((bool)((IDictionary)tracked["tracking"])["Head"])
        {
            (body * neck * Bone(bones, "Head")).ToAngles(out headTurn, out headNod, out headTilt);
            headTurn = Beyond(headTurn, StillDegrees);
            headNod = Beyond(headNod, StillDegrees);
            headTilt = Beyond(headTilt, StillDegrees);
        }
        var moved = tracked["headOffset"] as IList; // metres from the resting place
        if (moved != null)
        {
            across = Convert.ToDouble(moved[0]);
            up = Convert.ToDouble(moved[1]);
            double settle = 1 - Math.Exp(-seconds / SettleSeconds);
            middleAcross += (across - middleAcross) * settle;
            middleUp += (up - middleUp) * settle;
            across = Beyond(across - middleAcross, StillMetres);
            up = Beyond(up - middleUp, StillMetres);
        }

        // For the avatar's right, which is -X, the waist bends by a positive angle.
        double sway = Number(settings, "sway"), quickness = Quickest * Math.Pow(Softest / Quickest, Number(settings, "softness"));
        double bend = waist.Follow(Limit(sway * (HeadTiltToWaist * headTilt - HeadTurnToWaist * headTurn - HeadToWaist * across), MaxWaist), quickness, seconds);
        double twist = turn.Follow(Limit(Number(settings, "turn") * HeadTurnToBody * headTurn, MaxTurn), quickness, seconds);
        double lean = nod.Follow(Limit(Number(settings, "nod") * HeadNodToBody * headNod, MaxNod), quickness, seconds);
        double slide = hips.Follow(Limit(sway * HeadToHips * across, MaxHips), quickness, seconds);
        double rise = height.Follow(Limit(Number(settings, "bounce") * HeadToHeight * up, MaxHeight), quickness, seconds);

        Rotation addSpine = Rotation.AboutZ(bend) * Rotation.AboutX(lean / 2);
        Rotation addChest = Rotation.AboutZ(-ChestBendsBack * bend) * Rotation.AboutY(twist) * Rotation.AboutX(lean / 2);
        // The neck undoes all of it, so the head stays turned as tracked.
        Rotation after = Bone(bones, "Hips") * spine * addSpine * chest * addChest * Bone(bones, "UpperChest");
        Rotation addNeck = neck.Inverse * after.Inverse * body * neck;
        setPose["mode"] = "add";
        setPose["bones"] = new Dictionary<string, object> {
            { "Spine", addSpine.ToArray() }, { "Chest", addChest.ToArray() }, { "Neck", addNeck.ToArray() },
        };
        setPose["offset"] = new[] { slide, rise, 0 };
    }
}

// The app's WebSocket channel. PROTOCOL.md describes the messages.
class App : IDisposable
{
    readonly ClientWebSocket socket = new ClientWebSocket();
    readonly JavaScriptSerializer json = new JavaScriptSerializer();
    readonly byte[] buffer = new byte[65536];

    public void Connect(string url)
    {
        socket.Options.Proxy = null;
        socket.ConnectAsync(new Uri(url), CancellationToken.None).GetAwaiter().GetResult();
    }

    public void Send(Dictionary<string, object> message)
    {
        byte[] bytes = Encoding.UTF8.GetBytes(json.Serialize(message));
        socket.SendAsync(new ArraySegment<byte>(bytes), WebSocketMessageType.Text, true, CancellationToken.None).GetAwaiter().GetResult();
    }

    // The next message, or null when the app closed the connection. Also answers the app's pings.
    public IDictionary Receive()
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
            return (IDictionary)json.DeserializeObject(Encoding.UTF8.GetString(text.GetBuffer(), 0, (int)text.Length));
        }
    }

    public void Dispose() { socket.Dispose(); }
}

static class Program
{
    const int PosesPerSecond = 60; // more than the app needs to look smooth, but it halves the delay
    const int HoldMilliseconds = 500;

    static readonly Dictionary<string, string[]> Texts = new Dictionary<string, string[]> { // working, needs Seated mode
        { "en", new[] { "The body follows your head", "Switch to Seated mode to use Body Sway" } },
        { "pt_BR", new[] { "O corpo segue a sua cabeça", "Mude para o modo Sentado para usar o Balanço do corpo" } },
        { "es", new[] { "El cuerpo sigue tu cabeza", "Cambia al modo Sentado para usar el Balanceo del cuerpo" } },
        { "fr", new[] { "Le corps suit votre tête", "Passez en mode Assis pour utiliser le Balancement du corps" } },
        { "ja", new[] { "体が頭の動きについていきます", "「ボディスウェイ」を使うには、座りモードに切り替えてください" } },
        { "zh_CN", new[] { "身体会跟随头部动作", "请切换到坐姿模式以使用身体摆动" } },
    };

    static Dictionary<string, object> Message(string type) { return new Dictionary<string, object> { { "type", type } }; }

    static bool IsSeated(IDictionary state) { return (string)state["bodyMode"] == "seated"; }

    static void ShowStatus(App app, string language, bool seated)
    {
        string[] texts;
        if (!Texts.TryGetValue(language, out texts))
            texts = Texts["en"];
        var message = Message("status");
        message["level"] = seated ? "ok" : "warning";
        message["text"] = texts[seated ? 0 : 1];
        app.Send(message);
    }

    static void Run(App app, string token)
    {
        var hello = Message("hello");
        hello["api"] = 1;
        hello["token"] = token;
        app.Send(hello);
        IDictionary welcome = app.Receive();
        if (welcome == null || (string)welcome["type"] != "welcome")
            throw new InvalidOperationException("the app refused the connection: " + (welcome == null ? "closed" : welcome["message"]));
        var settings = (IDictionary)welcome["settings"];
        string language = (string)welcome["language"];
        bool seated = IsSeated((IDictionary)welcome["state"]);
        ShowStatus(app, language, seated);
        var subscribe = Message("subscribe");
        subscribe["rate"] = PosesPerSecond;
        app.Send(subscribe);

        var sway = new BodySway();
        double last = double.NaN;
        while (true)
        {
            IDictionary message = app.Receive();
            if (message == null)
                return;
            switch ((string)message["type"])
            {
                case "shutdown":
                    return;
                case "error":
                    Console.WriteLine("The app says: " + message["message"]);
                    break;
                case "settings":
                    settings = (IDictionary)message["settings"];
                    break;
                case "state":
                    bool nowSeated = IsSeated((IDictionary)message["state"]);
                    if (nowSeated == seated)
                        break;
                    seated = nowSeated;
                    ShowStatus(app, language, seated);
                    if (!seated) // the camera follows the whole body there
                    {
                        app.Send(Message("release"));
                        sway = new BodySway();
                    }
                    break;
                case "pose":
                    double time = Convert.ToDouble(message["time"]);
                    double seconds = double.IsNaN(last) ? 0 : time - last;
                    last = time;
                    if (!seated)
                        break;
                    var pose = Message("setPose");
                    sway.Move(message, settings, seconds, pose);
                    pose["holdMs"] = HoldMilliseconds;
                    app.Send(pose);
                    break;
            }
        }
    }

    static int Main()
    {
        Console.OutputEncoding = new UTF8Encoding(false);
        string url = Environment.GetEnvironmentVariable("VMAB_EXTENSION_URL"), token = Environment.GetEnvironmentVariable("VMAB_EXTENSION_TOKEN");
        if (string.IsNullOrEmpty(url) || string.IsNullOrEmpty(token))
        {
            Console.WriteLine("This is an extension: VMagic All Body starts it.");
            return 1;
        }
        using (var app = new App())
        {
            try
            {
                app.Connect(url);
                Run(app, token);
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
