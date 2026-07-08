param([string]$File = "C:\work\untrunc-master\testbed\original\C7418.MP4")
Add-Type -TypeDefinition @'
using System;
using System.IO;
using System.Collections.Generic;
using System.Text;
public static class Moov {
    static uint U32(byte[] b, long o){ return (uint)((b[o]<<24)|(b[o+1]<<16)|(b[o+2]<<8)|b[o+3]); }
    static ulong U64(byte[] b, long o){ ulong h=U32(b,o); return (h<<32)|U32(b,o+4); }
    static string FourCC(byte[] b, long o){ return "" + (char)b[o] + (char)b[o+1] + (char)b[o+2] + (char)b[o+3]; }

    // find all atoms of name within [start,end), return list of (contentStart, contentEnd)
    static List<long[]> Find(byte[] b, long start, long end, string name) {
        var res = new List<long[]>();
        long o = start;
        while (o + 8 <= end) {
            long size = U32(b,o);
            string n = FourCC(b,o+4);
            long hdr = 8;
            if (size == 1) { size = (long)U64(b,o+8); hdr = 16; }
            if (size < 8 || o+size > end) break;
            if (n == name) res.Add(new long[]{o+hdr, o+size});
            o += size;
        }
        return res;
    }
    // recursive find first
    static long[] First(byte[] b, long start, long end, string name) {
        var l = Find(b,start,end,name);
        return l.Count>0 ? l[0] : null;
    }

    public static string Run(string path) {
        var sb = new StringBuilder();
        byte[] b;
        using (var fs=File.OpenRead(path)) {
            // load whole file? 512MB too big. Load first 8MB (ftyp+moov usually at start OR end).
            // Sony puts moov at END. Load last 4MB.
            long len = fs.Length;
            int tail = (int)Math.Min(8L*1024*1024, len);
            b = new byte[len]; // we need absolute offsets; but 512MB in RAM is heavy.
            // Instead: memory-map style not available; load full is too big. Load tail region only and adjust.
            fs.Seek(len - tail, SeekOrigin.Begin);
            byte[] t = new byte[tail];
            fs.Read(t,0,tail);
            b = t;
        }
        long moovStart=-1, moovEnd=-1;
        // scan for 'moov'
        for (long o=0;o+8<=b.Length;o++){
            if (FourCC(b,o+4)=="moov"){ long size=U32(b,o); long hdr=8; if(size==1){size=(long)U64(b,o+8);hdr=16;} if(size>=8 && o+size<=b.Length){ moovStart=o+hdr; moovEnd=o+size; break;} }
        }
        if (moovStart<0){ return "moov no encontrado en la cola (probar otra region)"; }
        sb.AppendLine("moov hallado en la cola.");
        // find each trak, identify handler, get stco/stsz/stsc
        var traks = Find(b, moovStart, moovEnd, "trak");
        sb.AppendLine("traks: "+traks.Count);
        foreach (var tk in traks) {
            var mdia = First(b, tk[0], tk[1], "mdia");
            if (mdia==null) continue;
            var hdlr = First(b, mdia[0], mdia[1], "hdlr");
            string handler="?";
            if (hdlr!=null) handler = FourCC(b, hdlr[0]+8); // handler type at +8
            var minf = First(b, mdia[0], mdia[1], "minf");
            if (minf==null) continue;
            var stbl = First(b, minf[0], minf[1], "stbl");
            if (stbl==null) continue;
            // codec from stsd
            var stsd = First(b, stbl[0], stbl[1], "stsd");
            string codec="?";
            if (stsd!=null) codec = FourCC(b, stsd[0]+8+8); // entry fourcc
            var stco = First(b, stbl[0], stbl[1], "stco");
            var co64 = First(b, stbl[0], stbl[1], "co64");
            var stsz = First(b, stbl[0], stbl[1], "stsz");
            sb.AppendLine(string.Format("--- trak handler={0} codec={1}", handler, codec));
            if (codec != "twos" && codec != "sowt" && codec != "ipcm" && handler!="soun") continue;
            // audio track: dump first few chunk offsets and sizes
            if (stco!=null) {
                uint n = U32(b, stco[0]+4);
                sb.AppendLine("  stco chunks: "+n+" (primeros offsets absolutos):");
                for (uint k=0;k<Math.Min(n,6u);k++){ uint off=U32(b, stco[0]+8+4*k); sb.AppendLine("    chunk "+k+" @ "+off+"  (0x"+off.ToString("x")+")"); }
            } else if (co64!=null) {
                uint n = U32(b, co64[0]+4);
                sb.AppendLine("  co64 chunks: "+n+" (primeros offsets):");
                for (uint k=0;k<Math.Min(n,6u);k++){ ulong off=U64(b, co64[0]+8+8*k); sb.AppendLine("    chunk "+k+" @ "+off); }
            }
            if (stsz!=null) {
                uint ssz = U32(b, stsz[0]+4);
                uint n = U32(b, stsz[0]+8);
                sb.AppendLine("  stsz: sample_size="+ssz+" count="+n);
            }
        }
        return sb.ToString();
    }
}
'@
[Moov]::Run($File)
