using System;
using System.IO;
using System.Text;
using System.Linq;
using System.Collections.Generic;
using dnlib.DotNet;
using dnlib.DotNet.Emit;
using dnlib.DotNet.Writer;

class P {
    static string B(string s){ return Convert.ToBase64String(Encoding.UTF8.GetBytes(s)); }
    static string U(string s){ return Encoding.UTF8.GetString(Convert.FromBase64String(s)); }

    static string Ctx(IList<Instruction> ins, int i) {
        var sb = new StringBuilder();
        int n = 0;
        for (int j = i + 1; j < ins.Count && n < 6; j++) {
            var x = ins[j];
            if (x.OpCode.FlowControl == FlowControl.Call || x.OpCode.Code == Code.Newobj || x.OpCode.Code == Code.Stfld || x.OpCode.Code == Code.Stsfld) {
                var m = x.Operand as IMethod; var f = x.Operand as IField;
                if (m != null) sb.Append(m.DeclaringType.Name + "::" + m.Name + ";");
                else if (f != null) sb.Append("fld:" + f.Name + ";");
                n++;
            }
        }
        return sb.ToString();
    }

    static void Main(string[] a) {
        var mod = ModuleDefMD.Load(a[1]);
        if (a[0] == "dump") {
            using (var w = new StreamWriter(a[2], false, new UTF8Encoding(false))) {
                foreach (var t in mod.GetTypes()) foreach (var m in t.Methods) {
                    if (!m.HasBody) continue;
                    var ins = m.Body.Instructions;
                    for (int i = 0; i < ins.Count; i++) {
                        if (ins[i].OpCode.Code != Code.Ldstr) continue;
                        // previous call (for comparisons etc.)
                        string prev = "";
                        if (i > 0 && ins[i-1].Operand is IMethod) prev = ((IMethod)ins[i-1].Operand).Name;
                        w.WriteLine(t.FullName + "\t" + m.Name + "\t" + ins[i].Offset + "\t" + B((string)ins[i].Operand) + "\t" + prev + "\t" + Ctx(ins, i));
                    }
                }
            }
        } else if (a[0] == "patch") {
            // map file lines: type \t method \t offset(or *) \t b64orig \t b64new
            var rules = new List<string[]>();
            foreach (var line in File.ReadAllLines(a[2])) { if (line.Trim().Length == 0) continue; rules.Add(line.Split('\t')); }
            var byStr = new Dictionary<string, string>();
            var byLoc = new Dictionary<string, string>();
            foreach (var r in rules) {
                var o = U(r[3]); var nw = U(r[4]);
                if (r[0] == "*") byStr[o] = nw; else byLoc[r[0] + "|" + r[1] + "|" + r[2] + "|" + o] = nw;
            }
            int cnt = 0;
            foreach (var t in mod.GetTypes()) foreach (var m in t.Methods) {
                if (!m.HasBody) continue;
                var ins = m.Body.Instructions;
                for (int i = 0; i < ins.Count; i++) {
                    if (ins[i].OpCode.Code != Code.Ldstr) continue;
                    var s = (string)ins[i].Operand; string nw;
                    if (byLoc.TryGetValue(t.FullName + "|" + m.Name + "|" + ins[i].Offset + "|" + s, out nw) || byStr.TryGetValue(s, out nw)) { ins[i].Operand = nw; cnt++; }
                }
            }
            var opts = new ModuleWriterOptions(mod);
            opts.MetadataOptions.Flags |= MetadataFlags.PreserveAll;
            opts.Logger = DummyLogger.NoThrowInstance;
            mod.Write(a[3], opts);
            Console.WriteLine("patched " + cnt);
        }
    }
}
