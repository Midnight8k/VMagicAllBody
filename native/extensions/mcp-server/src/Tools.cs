// Copyright (c) 2026 Midnight8k
// SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;

// What the AI can do; tools.json describes each tool to it.
class Tools : IDisposable
{
    const double MaxSeconds = 600, UsualSeconds = 5, MinSeconds = 0.1;
    const double MaxAnimation = 60; // seconds, once through
    const int MaxKeyframes = 200, MaxLoops = 100;
    const int PoseMilliseconds = 3000, PoseRate = 10;
    const int CameraPolls = 40, CameraPollMilliseconds = 250;

    readonly AppChannel app;
    readonly Mover mover;
    readonly HashSet<string> bones, expressions;
    readonly object readingPose = new object();
    readonly AutoResetEvent poseCame = new AutoResetEvent(false);
    volatile Dictionary<string, object> pose;

    public Tools(AppChannel app, Dictionary<string, object> welcome)
    {
        this.app = app;
        mover = new Mover(app);
        bones = new HashSet<string>(((object[])welcome["bones"]).Cast<string>());
        expressions = new HashSet<string>(((object[])welcome["expressions"]).Cast<string>());
        app.Told += (type, message) =>
        {
            if (type != "pose")
                return;
            pose = message;
            poseCame.Set();
        };
    }

    public Dictionary<string, object> Call(string name, Dictionary<string, object> arguments)
    {
        try
        {
            Dictionary<string, object> result = Run(name, arguments);
            return result.ContainsKey("content") ? result : Mcp.Text(Json.Write(result));
        }
        catch (ToolProblem problem)
        {
            return Mcp.Text(problem.Message, true);
        }
        catch (Exception error) // one tool that goes wrong must not end the program, and with it all the others
        {
            Console.WriteLine(name + " went wrong: " + error);
            return Mcp.Text("The AI control extension could not do this because of a mistake in it. Its log says more.", true);
        }
    }

    Dictionary<string, object> Run(string name, Dictionary<string, object> arguments)
    {
        switch (name)
        {
            case "get_status": return app.Request("getStatus", arguments);
            case "get_settings": return Settings(arguments);
            case "change_settings": return app.Request("setSettings", Json.Object("values", Json.Get(arguments, "settings")));
            case "set_camera": return SetCamera(arguments);
            case "calibrate": return app.Request("calibrate", arguments);
            case "open_avatar": return app.Request("openAvatar", arguments);
            case "set_avatar_window": return app.Request("setAvatarWindow", arguments);
            case "set_view": return app.Request("setView", arguments);
            case "take_picture": return Picture(arguments);
            case "get_pose": return Pose(arguments);
            case "set_pose": return SetPose(arguments);
            case "play_animation": return Animate(arguments);
            case "release_pose":
                mover.Perform(null);
                return Json.Object("done", true);
            case "get_extensions": return app.Request("getExtensions", arguments);
            case "change_extension": return app.Request("setExtension", arguments);
            case "show_window":
                app.Request("showWindow", arguments);
                return Json.Object("done", true, "note", "The window is on the user's screen now. What happens in it is up to them.");
            case "reset":
                app.Request("reset", arguments);
                return Json.Object("done", true);
        }
        throw new ToolProblem("There is no tool \"" + name + "\".");
    }

    // ------------------------------------------------------------------ the app

    Dictionary<string, object> Settings(Dictionary<string, object> arguments)
    {
        string group = Json.Get(arguments, "group") as string;
        Dictionary<string, object> all = app.Request("getSettings", Json.Object());
        if (string.IsNullOrEmpty(group))
            return all;
        object[] some = ((object[])all["settings"]).Where(s => ((string)Json.Get(s, "key")).StartsWith(group + ".", StringComparison.Ordinal)).ToArray();
        if (some.Length == 0)
            throw new ToolProblem("There is no group \"" + group + "\". Leave it out to get every setting.");
        return Json.Object("settings", some);
    }

    // A camera takes a moment to start: the answer says whether it did.
    Dictionary<string, object> SetCamera(Dictionary<string, object> arguments)
    {
        Dictionary<string, object> status = app.Request("setCamera", arguments);
        for (int i = 0; i < CameraPolls && Json.Get(Json.Get(status, "camera"), "state") as string == "starting"; ++i)
        {
            Thread.Sleep(CameraPollMilliseconds);
            status = app.Request("getStatus", Json.Object());
        }
        return Json.Object("camera", status["camera"], "problems", status["problems"]);
    }

    Dictionary<string, object> Picture(Dictionary<string, object> arguments)
    {
        Dictionary<string, object> picture = app.Request("getPicture", arguments);
        return Json.Object("content", new object[] {
            Json.Object("type", "image", "data", picture["png"], "mimeType", "image/png"),
            Json.Object("type", "text", "text", picture["width"] + " x " + picture["height"] + " pixels"),
        });
    }

    // ------------------------------------------------------------------ the avatar's pose

    Dictionary<string, object> Pose(Dictionary<string, object> arguments)
    {
        string stage = Json.Get(arguments, "stage") as string ?? "final";
        bool fingers = Json.Get(arguments, "fingers") as bool? ?? false;
        Dictionary<string, object> now;
        lock (readingPose)
        {
            app.Ask(Json.Object("type", "subscribe", "rate", PoseRate, "stage", stage));
            poseCame.Reset(); // one that came before may be of the other stage
            bool came = poseCame.WaitOne(PoseMilliseconds);
            now = pose;
            app.Ask(Json.Object("type", "subscribe", "rate", 0));
            if (!came)
                throw new ToolProblem("The app sent no pose. Try again in a moment.");
        }
        var degrees = new Dictionary<string, object>();
        foreach (KeyValuePair<string, object> bone in (Dictionary<string, object>)now["bones"])
        {
            if (!fingers && (bone.Key.EndsWith("Proximal") || bone.Key.EndsWith("Intermediate") || bone.Key.EndsWith("Distal")))
                continue;
            double[] q = ((object[])bone.Value).Select(Convert.ToDouble).ToArray();
            degrees[bone.Key] = new Rotation(q[0], q[1], q[2], q[3]).ToDegrees();
        }
        return Json.Object("stage", now["stage"], "bones", degrees, "expressions", now["expressions"], "tracking", now["tracking"], "hips", now["hips"]);
    }

    Dictionary<string, object> SetPose(Dictionary<string, object> arguments)
    {
        Keyframe frame = ReadFrame(arguments, "the pose");
        if (frame.Bones.Count == 0 && frame.Expressions.Count == 0 && frame.Offset == null)
            throw new ToolProblem("Give at least one of \"bones\", \"expressions\" and \"offset\".");
        double seconds = Number(arguments, "seconds", UsualSeconds, MinSeconds, MaxSeconds);
        return Perform(arguments, new List<Keyframe> { frame }, seconds);
    }

    Dictionary<string, object> Animate(Dictionary<string, object> arguments)
    {
        var given = Json.Get(arguments, "keyframes") as object[];
        if (given == null || given.Length < 2 || given.Length > MaxKeyframes)
            throw new ToolProblem("\"keyframes\" must be a list of 2 to " + MaxKeyframes + " keyframes.");
        var frames = new List<Keyframe>();
        for (int i = 0; i < given.Length; ++i)
        {
            string name = "keyframe " + (i + 1);
            var values = given[i] as Dictionary<string, object>;
            if (values == null)
                throw new ToolProblem(name + " must be an object.");
            Keyframe frame = ReadFrame(values, name);
            if (!values.ContainsKey("at"))
                throw new ToolProblem(name + " needs \"at\", its time in seconds.");
            frame.At = Number(values, "at", 0, 0, MaxAnimation);
            if (i == 0 ? frame.At != 0 : frame.At <= frames[i - 1].At)
                throw new ToolProblem("\"at\" must be 0 in the first keyframe and grow with each one.");
            frames.Add(frame);
        }
        double loops = Number(arguments, "loops", 1, 1, MaxLoops);
        if (loops != Math.Floor(loops))
            throw new ToolProblem("\"loops\" must be a whole number.");
        return Perform(arguments, frames, Math.Min(MaxSeconds, frames[frames.Count - 1].At * loops));
    }

    Dictionary<string, object> Perform(Dictionary<string, object> arguments, List<Keyframe> frames, double seconds)
    {
        string mode = Json.Get(arguments, "mode") as string ?? "replace";
        if (mode != "replace" && mode != "add")
            throw new ToolProblem("\"mode\" must be \"replace\" or \"add\".");
        mover.Perform(new Performance { Keyframes = frames, Seconds = seconds, Mode = mode, Weight = Number(arguments, "weight", 1, 0, 1) });
        return Json.Object("started", true, "seconds", seconds, "note", "It runs by itself and ends by itself; then the avatar follows the user again.");
    }

    Keyframe ReadFrame(Dictionary<string, object> values, string what)
    {
        var frame = new Keyframe();
        foreach (KeyValuePair<string, object> bone in Members(values, "bones", what))
        {
            if (!bones.Contains(bone.Key))
                throw new ToolProblem("There is no bone \"" + bone.Key + "\". There are: " + string.Join(", ", bones) + ".");
            if (bone.Key == "Hips")
                throw new ToolProblem("Hips cannot be turned. Turn the Spine and the legs, or move the body with \"offset\".");
            frame.Bones[bone.Key] = Rotation.FromDegrees(Three(bone.Value, "\"" + bone.Key + "\" in " + what + " must be degrees [x, y, z]."));
        }
        foreach (KeyValuePair<string, object> expression in Members(values, "expressions", what))
        {
            if (!expressions.Contains(expression.Key))
                throw new ToolProblem("There is no expression \"" + expression.Key + "\". There are: " + string.Join(", ", expressions) + ".");
            if (!Json.IsNumber(expression.Value))
                throw new ToolProblem("\"" + expression.Key + "\" in " + what + " must be a number.");
            frame.Expressions[expression.Key] = Convert.ToDouble(expression.Value);
        }
        object offset = Json.Get(values, "offset");
        if (offset != null)
            frame.Offset = Three(offset, "\"offset\" in " + what + " must be metres [x, y, z].");
        return frame;
    }

    static Dictionary<string, object> Members(Dictionary<string, object> values, string key, string what)
    {
        object given = Json.Get(values, key);
        var members = given as Dictionary<string, object>;
        if (given != null && members == null)
            throw new ToolProblem("\"" + key + "\" in " + what + " must be an object.");
        return members ?? new Dictionary<string, object>();
    }

    static double[] Three(object value, string problem)
    {
        var numbers = value as object[];
        if (numbers == null || numbers.Length != 3 || !numbers.All(Json.IsNumber))
            throw new ToolProblem(problem);
        double[] result = numbers.Select(Convert.ToDouble).ToArray();
        if (result.Any(n => !(Math.Abs(n) <= 3600)))
            throw new ToolProblem(problem);
        return result;
    }

    static double Number(Dictionary<string, object> values, string key, double usual, double least, double most)
    {
        object given = Json.Get(values, key);
        if (given == null)
            return usual;
        double number = Json.IsNumber(given) ? Convert.ToDouble(given) : double.NaN;
        if (!(number >= least && number <= most))
            throw new ToolProblem("\"" + key + "\" must be a number from " + least + " to " + most + ".");
        return number;
    }

    public void Dispose() { mover.Dispose(); }
}
