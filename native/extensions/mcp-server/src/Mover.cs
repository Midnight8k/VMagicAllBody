// Copyright (c) 2026 Midnight8k
// SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using System.Net.WebSockets;
using System.Threading;

// The app's axes: +X is the avatar's left, +Y up, +Z toward the camera.
struct Rotation
{
    public readonly double X, Y, Z, W;

    public Rotation(double x, double y, double z, double w) { X = x; Y = y; Z = z; W = w; }

    // Degrees about X, then about Y, then about Z, all of them axes of the avatar in its T-pose.
    public static Rotation FromDegrees(double[] degrees)
    {
        double x = degrees[0] * Math.PI / 360, y = degrees[1] * Math.PI / 360, z = degrees[2] * Math.PI / 360;
        return new Rotation(0, 0, Math.Sin(z), Math.Cos(z)) * new Rotation(0, Math.Sin(y), 0, Math.Cos(y)) * new Rotation(Math.Sin(x), 0, 0, Math.Cos(x));
    }

    public double[] ToDegrees()
    {
        double x = Math.Atan2(2 * (W * X + Y * Z), 1 - 2 * (X * X + Y * Y));
        double y = Math.Asin(Math.Max(-1, Math.Min(1, 2 * (W * Y - Z * X))));
        double z = Math.Atan2(2 * (W * Z + X * Y), 1 - 2 * (Y * Y + Z * Z));
        return new[] { x, y, z }.Select(angle => Math.Round(angle * 180 / Math.PI, 1)).ToArray();
    }

    // `b` inside `a`.
    public static Rotation operator *(Rotation a, Rotation b)
    {
        return new Rotation(a.W * b.X + a.X * b.W + a.Y * b.Z - a.Z * b.Y,
                            a.W * b.Y - a.X * b.Z + a.Y * b.W + a.Z * b.X,
                            a.W * b.Z + a.X * b.Y - a.Y * b.X + a.Z * b.W,
                            a.W * b.W - a.X * b.X - a.Y * b.Y - a.Z * b.Z);
    }

    public static Rotation Between(Rotation a, Rotation b, double share)
    {
        double dot = a.X * b.X + a.Y * b.Y + a.Z * b.Z + a.W * b.W;
        double sign = dot < 0 ? -1 : 1; // the shorter way round
        double angle = Math.Acos(Math.Min(1, Math.Abs(dot)));
        double first = 1 - share, second = share;
        if (angle > 1e-3)
        {
            first = Math.Sin((1 - share) * angle) / Math.Sin(angle);
            second = Math.Sin(share * angle) / Math.Sin(angle);
        }
        second *= sign;
        double x = first * a.X + second * b.X, y = first * a.Y + second * b.Y, z = first * a.Z + second * b.Z, w = first * a.W + second * b.W;
        double length = Math.Sqrt(x * x + y * y + z * z + w * w);
        return new Rotation(x / length, y / length, z / length, w / length);
    }

    public double[] ToArray() { return new[] { X, Y, Z, W }; }
}

// How the avatar looks at one moment of a performance. What is left out stays as tracked.
class Keyframe
{
    public double At; // seconds
    public Dictionary<string, Rotation> Bones = new Dictionary<string, Rotation>();
    public Dictionary<string, double> Expressions = new Dictionary<string, double>();
    public double[] Offset; // metres, or null
}

class Performance
{
    public List<Keyframe> Keyframes; // in the order of time; the first one is at 0
    public double Seconds;           // all in all
    public string Mode = "replace";
    public double Weight = 1;

    double Length { get { return Keyframes[Keyframes.Count - 1].At; } }
    public bool IsStill { get { return Keyframes.Count == 1; } }

    public Keyframe At(double seconds)
    {
        double time = IsStill ? 0 : seconds % Length;
        var now = new Keyframe();
        foreach (string bone in Keyframes.SelectMany(k => k.Bones.Keys).Distinct())
            now.Bones[bone] = Value(time, k => k.Bones.ContainsKey(bone), k => k.Bones[bone], Rotation.Between);
        foreach (string name in Keyframes.SelectMany(k => k.Expressions.Keys).Distinct())
            now.Expressions[name] = Value(time, k => k.Expressions.ContainsKey(name), k => k.Expressions[name], (a, b, share) => a + (b - a) * share);
        if (Keyframes.Any(k => k.Offset != null))
            now.Offset = Value(time, k => k.Offset != null, k => k.Offset, (a, b, share) => a.Zip(b, (p, q) => p + (q - p) * share).ToArray());
        return now;
    }

    // Between the keyframes that say something about it, starting and arriving softly.
    T Value<T>(double time, Func<Keyframe, bool> has, Func<Keyframe, T> of, Func<T, T, double, T> between)
    {
        Keyframe before = null, after = null;
        foreach (Keyframe keyframe in Keyframes.Where(has))
        {
            if (keyframe.At <= time)
                before = keyframe;
            else if (after == null)
                after = keyframe;
        }
        if (before == null || after == null)
            return of(before ?? after);
        double share = (time - before.At) / (after.At - before.At);
        return between(of(before), of(after), share * share * (3 - 2 * share));
    }
}

// Keeps telling the app how to hold the avatar: what an extension sets lasts only a moment by itself, so that
// nothing stays behind if this program ends.
class Mover : IDisposable
{
    const int MovingMilliseconds = 33, StillMilliseconds = 300, HoldMilliseconds = 1000;

    readonly AppChannel app;
    readonly AutoResetEvent changed = new AutoResetEvent(false);
    readonly object guard = new object(); // of the two below
    Performance performance; // null: the avatar only follows the user
    bool stopped;

    public Mover(AppChannel app)
    {
        this.app = app;
        new Thread(Run) { IsBackground = true, Name = "mover" }.Start();
    }

    // Replaces what is being performed; null lets go.
    public void Perform(Performance next)
    {
        lock (guard)
            performance = next;
        changed.Set();
    }

    void Run()
    {
        Performance current = null;
        var clock = new Stopwatch();
        try
        {
            while (true)
            {
                Performance next;
                lock (guard)
                {
                    if (stopped)
                        return;
                    next = performance;
                }
                if (next != current)
                {
                    current = next;
                    clock.Restart();
                    if (current == null)
                        app.Send(Json.Object("type", "release"));
                }
                if (current == null)
                {
                    changed.WaitOne();
                    continue;
                }
                double now = clock.Elapsed.TotalSeconds;
                if (now >= current.Seconds)
                {
                    lock (guard)
                    {
                        if (performance == current)
                            performance = null;
                    }
                    continue;
                }
                Send(current, current.At(now));
                double rest = (current.Seconds - now) * 1000;
                changed.WaitOne((int)Math.Ceiling(Math.Min(rest, current.IsStill ? StillMilliseconds : MovingMilliseconds)));
            }
        }
        catch (WebSocketException) { } // the app is gone, and the program ends
        catch (InvalidOperationException) { }
    }

    // Always both messages: an empty one lets go of what an earlier performance moved.
    void Send(Performance how, Keyframe frame)
    {
        var pose = Json.Object("type", "setPose", "mode", how.Mode, "weight", how.Weight, "holdMs", HoldMilliseconds,
                               "bones", frame.Bones.ToDictionary(bone => bone.Key, bone => (object)bone.Value.ToArray()));
        if (frame.Offset != null)
            pose["offset"] = frame.Offset;
        app.Send(pose);
        app.Send(Json.Object("type", "setExpressions", "mode", how.Mode, "weight", how.Weight, "holdMs", HoldMilliseconds, "values", frame.Expressions));
    }

    public void Dispose()
    {
        lock (guard)
            stopped = true;
        changed.Set();
    }
}
