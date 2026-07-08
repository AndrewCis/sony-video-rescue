param([string]$Img = "C:\work\untrunc-master\testbed\carving\flashE.img", [long]$VideoStart, [long]$NextRtmd, [string]$Label)
Add-Type -TypeDefinition @'
using System;
using System.IO;
using System.Text;
public static class MapGop {
    static string Classify(byte[] b, int off, int len) {
        long zeros=0, sa=0, sd=0, n=0; int prev=0; bool first=true;
        for (int i=off; i+1<off+len && i+1<b.Length; i+=2) {
            if (b[i]==0 && b[i+1]==0) zeros++;
            int s=(short)((b[i]<<8)|b[i+1]);
            sa += s<0?-s:s;
            if(!first){int d=s-prev; sd+=d<0?-d:d;}
            prev=s; first=false; n++;
        }
        if(n<64) return "?";
        double zpct=100.0*zeros/n, ma=(double)sa/n, md=n>1?(double)sd/(n-1):0;
        if (zpct>90) return "CEROS";
        double ratio = ma>0? md/ma : 9;
        if (ma<800) return "casi-cero";
        if (ratio < 0.9) return string.Format("PCM(|s|{0:F0})", ma);
        return string.Format("video/ruido(r{0:F2})", ratio);
    }
    public static string Run(string img, long vs, long nr) {
        var sb=new StringBuilder();
        long span=nr-vs;
        int len=(int)Math.Min(span, 60L*1024*1024);
        byte[] b=new byte[len];
        using (var fs=File.OpenRead(img)){ fs.Seek(vs,SeekOrigin.Begin); int got=fs.Read(b,0,len); if(got<len) Array.Resize(ref b,got);}
        int BLK=131072; // 128KB
        sb.AppendLine("mapa del GOP (bloques de 128KB, offset relativo a video_start):");
        string run=""; int runStart=0;
        for (int off=0; off<b.Length; off+=BLK) {
            int l=Math.Min(BLK, b.Length-off);
            string c=Classify(b,off,l);
            // colapsar clase base (sin el numero)
            string cls = c.StartsWith("PCM")?"PCM":(c.StartsWith("video")?"video":(c.StartsWith("CEROS")?"CEROS":"casi-cero"));
            if (cls!=run) {
                if (run!="") sb.AppendLine(string.Format("  [{0,8}KB .. {1,8}KB] {2}", runStart/1024, off/1024, run));
                run=cls; runStart=off;
            }
        }
        if (run!="") sb.AppendLine(string.Format("  [{0,8}KB .. {1,8}KB] {2}", runStart/1024, b.Length/1024, run));
        return sb.ToString();
    }
}
'@
Write-Output "===== $Label  (video_start=0x$($VideoStart.ToString('x')) next_rtmd=0x$($NextRtmd.ToString('x')) span=$([math]::Round(($NextRtmd-$VideoStart)/1MB,2))MB)"
[MapGop]::Run($Img, $VideoStart, $NextRtmd)
