param([string]$Img="C:\work\untrunc-master\testbed\carving\flashE.img",[long]$VideoStart,[long]$NextRtmd,[string]$Label)
Add-Type -TypeDefinition @'
using System;
using System.IO;
using System.Text;
public static class AudLoc {
    public static string Run(string img, long vs, long nr) {
        var sb=new StringBuilder();
        long span=nr-vs;
        int len=(int)Math.Min(span, 60L*1024*1024);
        byte[] b=new byte[len];
        using(var fs=File.OpenRead(img)){ fs.Seek(vs,SeekOrigin.Begin); int g=fs.Read(b,0,len); if(g<len)Array.Resize(ref b,g);}
        // find last HEVC/H264 NAL start code (00 00 01) in the region
        long lastSC=-1;
        for (int i=0;i+3<b.Length;i++){ if(b[i]==0&&b[i+1]==0&&b[i+2]==1){ lastSC=i; } }
        sb.AppendLine("span video_start..next_rtmd = "+(span/1024)+"KB");
        sb.AppendLine("ultimo start-code NAL (00 00 01) @ "+(lastSC/1024)+"KB (rel video_start)");
        long afterVideo = lastSC>=0? lastSC : 0;
        long tail = b.Length - afterVideo;
        sb.AppendLine("bytes tras el ultimo NAL hasta fin de ventana: "+(tail/1024)+"KB");
        // characterize the tail region (candidate audio) in 32KB windows
        sb.AppendLine("caracterizacion de la cola (ventanas 32KB): |s|=amplitud media, r=|delta|/|s| (PCM<~0.9):");
        int BLK=32768; int shown=0;
        for (long o=afterVideo; o+2<b.Length && shown<30; o+=BLK){
            long sa=0,sd=0,n=0,zeros=0; int prev=0; bool first=true;
            for(long j=o;j+1<o+BLK && j+1<b.Length;j+=2){ if(b[(int)j]==0&&b[(int)j+1]==0)zeros++; int s=(short)((b[(int)j]<<8)|b[(int)j+1]); sa+=s<0?-s:s; if(!first){int d=s-prev;sd+=d<0?-d:d;} prev=s;first=false;n++;}
            if(n<64)break;
            double ma=(double)sa/n, md=n>1?(double)sd/(n-1):0, zp=100.0*zeros/n;
            string cls = zp>90?"CEROS":(ma<800?"casi-cero":(md<0.9*ma?"PCM":"video/ruido"));
            sb.AppendLine(string.Format("  +{0,6}KB |s|{1,6:F0} r{2,4:F2} z{3,3:F0}% -> {4}", (o)/1024, ma, ma>0?md/ma:9, zp, cls));
            shown++;
        }
        return sb.ToString();
    }
}
'@
Write-Output "===== $Label"
[AudLoc]::Run($Img,$VideoStart,$NextRtmd)
