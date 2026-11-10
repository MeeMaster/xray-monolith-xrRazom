// Zone totals from an optick_capture.py capture (.opt, or an older .raw); load with Add-Type -Path.
// Run: inclusive time per (thread, zone). Self: exclusive time, children subtracted, which also
// counts a self-nesting zone (xrCDB_ray::_stab) once. Callers: who encloses a zone, or (depth < 0)
// what runs directly inside it. Frames: main-thread frame times. Diff: per-frame change between
// two captures. Summary: the report tools\optick\gamma_coop_profile.ps1 writes per capture.
using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Text;

public static class OptickZones
{
    struct Ev { public long S, E; public string Name; }

    class Capture
    {
        public long Freq = 1;
        public List<string> Threads = new List<string>();
        public List<string> Descs = new List<string>();
        public double Ms(long ticks) { return ticks * 1000.0 / Freq; }
    }

    static string Str(byte[] d, ref int o)
    {
        int n = BitConverter.ToInt32(d, o);
        string s = Encoding.UTF8.GetString(d, o + 4, n);
        o += 4 + n;
        return s;
    }

    // Each response of the stream: (type, body). An .opt is the stream behind a 2-byte zlib header.
    static IEnumerable<KeyValuePair<int, byte[]>> Responses(string path)
    {
        Stream s = File.OpenRead(path);
        if (!path.EndsWith(".raw", StringComparison.OrdinalIgnoreCase))
        {
            s.ReadByte(); s.ReadByte();
            s = new DeflateStream(s, CompressionMode.Decompress);
        }
        using (var r = new BinaryReader(new BufferedStream(s, 1 << 20)))
        {
            while (true)
            {
                byte[] h = r.ReadBytes(12);
                if (h.Length < 12) yield break;
                int size = BitConverter.ToInt32(h, 4);
                byte[] b = r.ReadBytes(size);
                if (b.Length < size) yield break;
                yield return new KeyValuePair<int, byte[]>(BitConverter.ToUInt16(h, 8), b);
            }
        }
    }

    // Calls onFrame(capture, thread name, events in start order) for every event frame.
    static Capture Walk(string path, Action<Capture, string, List<Ev>> onFrame)
    {
        var c = new Capture();
        foreach (var kv in Responses(path))
        {
            byte[] b = kv.Value;
            if (kv.Key == 0)
            {
                int o = 4;
                c.Freq = BitConverter.ToInt64(b, o);
                o += 8 + 8 + 4 + 16;
                int nth = BitConverter.ToInt32(b, o); o += 4;
                for (int i = 0; i < nth; ++i) { o += 12; c.Threads.Add(Str(b, ref o)); o += 12; }
                int fibers = BitConverter.ToInt32(b, o); o += 4 + 8 * fibers;
                o += 4;
                int nd = BitConverter.ToInt32(b, o); o += 4;
                for (int i = 0; i < nd; ++i) { c.Descs.Add(Str(b, ref o)); Str(b, ref o); o += 17; }
            }
            else if (kv.Key == 1)
            {
                int th = BitConverter.ToInt32(b, 4);
                string tname = th >= 0 && th < c.Threads.Count ? c.Threads[th] : "?";
                int p = 32;   // board, thread, fiber, start, finish, frame type
                int ncat = BitConverter.ToInt32(b, p); p += 4 + 20 * ncat;
                int nev = BitConverter.ToInt32(b, p); p += 4;
                var evs = new List<Ev>(nev);
                for (int i = 0; i < nev; ++i)
                {
                    uint idx = BitConverter.ToUInt32(b, p + 16);
                    evs.Add(new Ev { S = BitConverter.ToInt64(b, p), E = BitConverter.ToInt64(b, p + 8),
                                     Name = idx < c.Descs.Count ? c.Descs[(int)idx] : "?" });
                    p += 20;
                }
                if (p != b.Length) throw new InvalidDataException("event frame size mismatch");
                onFrame(c, tname, evs);
            }
        }
        return c;
    }

    static void Add<T>(Dictionary<T, long> d, T k, long v) { long t; d.TryGetValue(k, out t); d[k] = t + v; }
    static void Inc<T>(Dictionary<T, int> d, T k) { int t; d.TryGetValue(k, out t); d[k] = t + 1; }

    static int MainFrames(Dictionary<string, int> calls)
    {
        int n; return calls.TryGetValue("Main Thread\tCPU Frame", out n) ? n : 0;
    }

    static string Table(Capture c, Dictionary<string, long> total, Dictionary<string, int> calls, string prefix, int top)
    {
        int frames = MainFrames(calls);
        var sb = new StringBuilder();
        // The freeze watchdog's one zone spans its whole sleeping life.
        foreach (var kv in total.Where(k => !k.Key.StartsWith("Freeze detecting thread\t"))
                                .Where(k => prefix.Length == 0 || k.Key.Split('\t')[1].StartsWith(prefix))
                                .OrderByDescending(k => k.Value).Take(top))
        {
            var parts = kv.Key.Split('\t');
            double t = c.Ms(kv.Value);
            sb.AppendLine(string.Format("{0,10:F1} ms {1,8:F3} ms/frame {2,8}x  {3,-22} {4}",
                t, frames > 0 ? t / frames : 0, calls[kv.Key], parts[0], parts[1]));
        }
        return sb.ToString();
    }

    public static string Run(string path, string prefix, int top)
    {
        var total = new Dictionary<string, long>();
        var calls = new Dictionary<string, int>();
        var c = Walk(path, (cap, th, evs) =>
        {
            foreach (var e in evs) { string k = th + "\t" + e.Name; Add(total, k, e.E - e.S); Inc(calls, k); }
        });
        return "main-thread frames: " + MainFrames(calls) + "\n" + Table(c, total, calls, prefix, top);
    }

    public static string Self(string path, string prefix, int top)
    {
        var self = new Dictionary<string, long>();
        var calls = new Dictionary<string, int>();
        var c = Walk(path, (cap, th, evs) =>
        {
            var stack = new List<int>();
            var child = new long[evs.Count];
            Action pop = () =>
            {
                int i = stack[stack.Count - 1];
                stack.RemoveAt(stack.Count - 1);
                string k = th + "\t" + evs[i].Name;
                Add(self, k, evs[i].E - evs[i].S - child[i]);
                Inc(calls, k);
            };
            for (int i = 0; i < evs.Count; ++i)
            {
                while (stack.Count > 0 && evs[stack[stack.Count - 1]].E <= evs[i].S) pop();
                if (stack.Count > 0) child[stack[stack.Count - 1]] += evs[i].E - evs[i].S;
                stack.Add(i);
            }
            while (stack.Count > 0) pop();
        });
        return "main-thread frames: " + MainFrames(calls) + " (self time)\n" + Table(c, self, calls, prefix, top);
    }

    // Self time of every zone on every thread inside the longest main-thread frame, clipped to it.
    public static string Worst(string path, int top)
    {
        long fs = 0, fe = 0;
        Walk(path, (cap, th, evs) =>
        {
            if (th != "Main Thread") return;
            foreach (var e in evs) if (e.Name == "CPU Frame" && e.E - e.S > fe - fs) { fs = e.S; fe = e.E; }
        });
        var self = new Dictionary<string, long>();
        var calls = new Dictionary<string, int>();
        var c = Walk(path, (cap, th, evs) =>
        {
            Func<Ev, long> clip = e => Math.Max(0, Math.Min(e.E, fe) - Math.Max(e.S, fs));
            var stack = new List<int>();
            var child = new long[evs.Count];
            Action pop = () =>
            {
                int i = stack[stack.Count - 1];
                stack.RemoveAt(stack.Count - 1);
                long t = clip(evs[i]) - child[i];
                if (clip(evs[i]) > 0) { string k = th + "\t" + evs[i].Name; Add(self, k, t); Inc(calls, k); }
            };
            for (int i = 0; i < evs.Count; ++i)
            {
                while (stack.Count > 0 && evs[stack[stack.Count - 1]].E <= evs[i].S) pop();
                if (stack.Count > 0) child[stack[stack.Count - 1]] += clip(evs[i]);
                stack.Add(i);
            }
            while (stack.Count > 0) pop();
        });
        calls["Main Thread\tCPU Frame"] = 1;
        return string.Format("worst frame {0:F1} ms; self time inside it, every thread\n", c.Ms(fe - fs))
             + Table(c, self, calls, "", top);
    }

    // Time of every <target> event on <thread>, keyed by its enclosing chain (innermost first, <depth> deep);
    // depth < 0 instead keys the zones directly inside <target> by name.
    public static string Callers(string path, string thread, string target, int depth, int top)
    {
        var total = new Dictionary<string, long>();
        var count = new Dictionary<string, int>();
        var c = Walk(path, (cap, th, evs) =>
        {
            if (th != thread) return;
            var stack = new List<Ev>();
            foreach (var e in evs)
            {
                while (stack.Count > 0 && stack[stack.Count - 1].E <= e.S) stack.RemoveAt(stack.Count - 1);
                if (depth < 0)
                {
                    if (stack.Count > 0 && stack[stack.Count - 1].Name == target) { Add(total, e.Name, e.E - e.S); Inc(count, e.Name); }
                }
                else if (e.Name == target)
                {
                    var chain = new List<string>();
                    for (int k = stack.Count - 1; k >= 0 && chain.Count < depth; --k)
                        if (stack[k].Name != target) chain.Add(stack[k].Name);
                    string key = chain.Count > 0 ? string.Join("  <  ", chain) : "(top level)";
                    Add(total, key, e.E - e.S); Inc(count, key);
                }
                stack.Add(e);
            }
        });
        var sb = new StringBuilder();
        foreach (var kv in total.OrderByDescending(k => k.Value).Take(top))
            sb.AppendLine(string.Format("{0,9:F1} ms {1,8}x  {2}", c.Ms(kv.Value), count[kv.Key], kv.Key));
        return sb.ToString();
    }

    public static string Frames(string path)
    {
        var ticks = new List<long>();
        var c = Walk(path, (cap, th, evs) =>
        {
            if (th != "Main Thread") return;
            foreach (var e in evs) if (e.Name == "CPU Frame") ticks.Add(e.E - e.S);
        });
        if (ticks.Count == 0) return "no main-thread frames";
        ticks.Sort();
        Func<double, double> pct = q => c.Ms(ticks[Math.Min(ticks.Count - 1, (int)(q * ticks.Count))]);
        return string.Format("frames {0}  mean {1:F2} ms  p50 {2:F2}  p95 {3:F2}  p99 {4:F2}  max {5:F2}  over 33 ms {6}",
            ticks.Count, c.Ms(ticks.Sum()) / ticks.Count, pct(0.50), pct(0.95), pct(0.99), c.Ms(ticks[ticks.Count - 1]),
            ticks.Count(t => c.Ms(t) > 33.0));
    }

    // ms per main-thread frame for every (thread, zone); recursive zones over-count, compare like with like.
    public static Dictionary<string, double> PerFrame(string path)
    {
        var r = new Dictionary<string, double>();
        foreach (var l in Run(path, "", int.MaxValue).Split('\n').Skip(1))
        {
            int x = l.IndexOf("x  ");
            if (x < 0) continue;
            var cols = l.Substring(0, x).Split(new[] { ' ' }, StringSplitOptions.RemoveEmptyEntries);
            r[l.Substring(x + 3).TrimEnd('\r')] = double.Parse(cols[2], System.Globalization.CultureInfo.InvariantCulture);
        }
        return r;
    }

    public static string Diff(string basePath, string testPath, int top)
    {
        var a = PerFrame(basePath);
        var b = PerFrame(testPath);
        var sb = new StringBuilder();
        foreach (var k in a.Keys.Concat(b.Keys).Distinct()
                            .Select(k => new { k, d = (b.ContainsKey(k) ? b[k] : 0) - (a.ContainsKey(k) ? a[k] : 0) })
                            .OrderByDescending(x => x.d).Take(top))
            sb.AppendLine(string.Format("{0,8:F3} ms/frame  base {1,7:F3}  test {2,7:F3}  {3}", k.d,
                a.ContainsKey(k.k) ? a[k.k] : 0, b.ContainsKey(k.k) ? b[k.k] : 0, k.k));
        return sb.ToString();
    }

    public static string Summary(string path)
    {
        var sb = new StringBuilder();
        sb.AppendLine("== " + Path.GetFileName(path));
        sb.AppendLine(Frames(path));
        sb.AppendLine("-- xrRazom zones (inclusive)");
        sb.Append(Run(path, "xrr", 30));
        sb.AppendLine("-- Lua and GC (inclusive)");
        foreach (var name in new[] { "CScriptBinder::shedule_Update", "seqLuaGC", "CLevel::script_gc" })
            sb.Append(Run(path, name, 4).Split(new[] { '\n' }, 2)[1]);
        sb.AppendLine("-- top self time, every thread");
        sb.Append(Self(path, "", 30));
        return sb.ToString();
    }
}
