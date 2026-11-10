// Zone totals from an optick_capture.py .raw stream; load with Add-Type -Path (see README.md).
// Run: inclusive time per (thread, zone). Callers: who encloses a zone, or (depth < 0) its children.
// Diff: per-frame change between two captures. A zone that nests in itself (xrCDB_ray::_stab) is
// counted once per level, so its inclusive sum over-counts.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;

public static class OptickZones
{
    static string Str(byte[] d, ref int o)
    {
        int n = BitConverter.ToInt32(d, o);
        string s = Encoding.UTF8.GetString(d, o + 4, n);
        o += 4 + n;
        return s;
    }

    // Time of every <target> event on <thread>, keyed by its enclosing chain (innermost first, <depth> deep);
    // depth < 0 instead keys the zones directly inside <target> by name.
    public static string Callers(string path, string thread, string target, int depth, int top)
    {
        var total = new Dictionary<string, long>();
        var count = new Dictionary<string, int>();
        long freq = 0;
        var threads = new List<string>();
        var descs = new List<string>();
        using (var f = new BinaryReader(File.OpenRead(path)))
        {
            long len = f.BaseStream.Length;
            while (f.BaseStream.Position + 12 <= len)
            {
                f.ReadUInt32();
                int size = f.ReadInt32();
                int type = f.ReadUInt16();
                f.ReadUInt16();
                if (type != 0 && type != 1) { f.BaseStream.Seek(size, SeekOrigin.Current); continue; }
                byte[] b = f.ReadBytes(size);
                if (type == 0)
                {
                    int o = 4;
                    freq = BitConverter.ToInt64(b, o);
                    o += 8 + 8 + 4 + 16;
                    int nth = BitConverter.ToInt32(b, o); o += 4;
                    for (int i = 0; i < nth; ++i) { o += 12; threads.Add(Str(b, ref o)); o += 12; }
                    int fibers = BitConverter.ToInt32(b, o); o += 4 + 8 * fibers;
                    o += 4;
                    int nd = BitConverter.ToInt32(b, o); o += 4;
                    for (int i = 0; i < nd; ++i) { descs.Add(Str(b, ref o)); Str(b, ref o); o += 17; }
                    continue;
                }
                int th = BitConverter.ToInt32(b, 4);
                if (th < 0 || th >= threads.Count || threads[th] != thread) continue;
                int p = 32;
                int ncat = BitConverter.ToInt32(b, p); p += 4 + 20 * ncat;
                int nev = BitConverter.ToInt32(b, p); p += 4;
                var stack = new List<KeyValuePair<long, string>>();
                for (int i = 0; i < nev; ++i)
                {
                    long s = BitConverter.ToInt64(b, p), e = BitConverter.ToInt64(b, p + 8);
                    uint idx = BitConverter.ToUInt32(b, p + 16);
                    p += 20;
                    string name = idx < descs.Count ? descs[(int)idx] : "?";
                    while (stack.Count > 0 && stack[stack.Count - 1].Key <= s) stack.RemoveAt(stack.Count - 1);
                    if (depth < 0)
                    {
                        // Children mode: time of each zone whose direct parent is <target>.
                        if (stack.Count > 0 && stack[stack.Count - 1].Value == target)
                        {
                            long t; total.TryGetValue(name, out t); total[name] = t + (e - s);
                            int c; count.TryGetValue(name, out c); count[name] = c + 1;
                        }
                    }
                    else if (name == target)
                    {
                        var chain = new List<string>();
                        for (int k = stack.Count - 1; k >= 0 && chain.Count < depth; --k)
                            if (stack[k].Value != target) chain.Add(stack[k].Value);
                        string key = chain.Count > 0 ? string.Join("  <  ", chain) : "(top level)";
                        long t; total.TryGetValue(key, out t); total[key] = t + (e - s);
                        int c; count.TryGetValue(key, out c); count[key] = c + 1;
                    }
                    stack.Add(new KeyValuePair<long, string>(e, name));
                }
            }
        }
        var sb = new StringBuilder();
        double ms = 1000.0 / freq;
        foreach (var kv in total.OrderByDescending(k => k.Value).Take(top))
            sb.AppendLine(string.Format("{0,9:F1} ms {1,8}x  {2}", kv.Value * ms, count[kv.Key], kv.Key));
        return sb.ToString();
    }

    // ms per main-thread frame for every (thread, zone); recursive zones over-count, compare like with like.
    public static Dictionary<string, double> PerFrame(string path)
    {
        var lines = Run(path, "", int.MaxValue).Split('\n');
        var r = new Dictionary<string, double>();
        foreach (var l in lines.Skip(1))
        {
            if (l.Trim().Length == 0) continue;
            int x = l.IndexOf("x  ");
            if (x < 0) continue;
            string key = l.Substring(x + 3).TrimEnd('\r');
            var cols = l.Substring(0, x).Split(new[] { ' ' }, StringSplitOptions.RemoveEmptyEntries);
            r[key] = double.Parse(cols[2], System.Globalization.CultureInfo.InvariantCulture);
        }
        return r;
    }

    public static string Diff(string basePath, string testPath, int top)
    {
        var a = PerFrame(basePath);
        var b = PerFrame(testPath);
        var keys = new HashSet<string>(a.Keys.Concat(b.Keys));
        var sb = new StringBuilder();
        foreach (var k in keys.Select(k => new { k, d = (b.ContainsKey(k) ? b[k] : 0) - (a.ContainsKey(k) ? a[k] : 0) })
                              .OrderByDescending(x => x.d).Take(top))
            sb.AppendLine(string.Format("{0,8:F3} ms/frame  base {1,7:F3}  test {2,7:F3}  {3}", k.d,
                a.ContainsKey(k.k) ? a[k.k] : 0, b.ContainsKey(k.k) ? b[k.k] : 0, k.k));
        return sb.ToString();
    }

    public static string Run(string path, string prefix, int top)
    {
        var total = new Dictionary<string, long>();
        var calls = new Dictionary<string, int>();
        long freq = 0;
        var threads = new List<string>();
        var descs = new List<string>();
        int mainFrames = 0;
        using (var f = new BinaryReader(File.OpenRead(path)))
        {
            long len = f.BaseStream.Length;
            while (f.BaseStream.Position + 12 <= len)
            {
                f.ReadUInt32();
                int size = f.ReadInt32();
                int type = f.ReadUInt16();
                f.ReadUInt16();
                if (type != 0 && type != 1) { f.BaseStream.Seek(size, SeekOrigin.Current); continue; }
                byte[] b = f.ReadBytes(size);
                if (type == 0)
                {
                    int o = 4;
                    freq = BitConverter.ToInt64(b, o);
                    o += 8 + 8 + 4 + 16;
                    int count = BitConverter.ToInt32(b, o); o += 4;
                    for (int i = 0; i < count; ++i) { o += 12; threads.Add(Str(b, ref o)); o += 12; }
                    int fibers = BitConverter.ToInt32(b, o); o += 4 + 8 * fibers;
                    o += 4;
                    int nd = BitConverter.ToInt32(b, o); o += 4;
                    for (int i = 0; i < nd; ++i) { descs.Add(Str(b, ref o)); Str(b, ref o); o += 17; }
                }
                else
                {
                    int thread = BitConverter.ToInt32(b, 4);
                    string tname = thread >= 0 && thread < threads.Count ? threads[thread] : "?";
                    int p = 32;
                    int ncat = BitConverter.ToInt32(b, p); p += 4 + 20 * ncat;
                    int nev = BitConverter.ToInt32(b, p); p += 4;
                    for (int i = 0; i < nev; ++i)
                    {
                        long s = BitConverter.ToInt64(b, p), e = BitConverter.ToInt64(b, p + 8);
                        uint idx = BitConverter.ToUInt32(b, p + 16);
                        p += 20;
                        string name = idx < descs.Count ? descs[(int)idx] : "?";
                        if (tname == "Main Thread" && name == "CPU Frame") ++mainFrames;
                        if (prefix.Length > 0 && !name.StartsWith(prefix)) continue;
                        string key = tname + "\t" + name;
                        long t; total.TryGetValue(key, out t); total[key] = t + (e - s);
                        int c; calls.TryGetValue(key, out c); calls[key] = c + 1;
                    }
                    if (p != b.Length) throw new InvalidDataException("event frame size mismatch");
                }
            }
        }
        var sb = new StringBuilder();
        sb.AppendLine("main-thread frames: " + mainFrames);
        double ms = 1000.0 / freq;
        foreach (var kv in total.OrderByDescending(k => k.Value).Take(top))
        {
            var parts = kv.Key.Split('\t');
            double t = kv.Value * ms;
            sb.AppendLine(string.Format("{0,10:F1} ms {1,8:F3} ms/frame {2,8}x  {3,-22} {4}",
                t, mainFrames > 0 ? t / mainFrames : 0, calls[kv.Key], parts[0], parts[1]));
        }
        return sb.ToString();
    }
}
