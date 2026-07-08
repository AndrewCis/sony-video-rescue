param([string]$Img = "C:\work\untrunc-master\testbed\carving\flashE.img", [long]$Start, [string]$Label)
Add-Type -TypeDefinition @'
using System;
using System.IO;
using System.Text;
public static class Diag {
    static bool IsRtmd(byte[] b, int i) {
        return b[i]==0x00 && b[i+1]==0x1c && b[i+2]==0x01 && b[i+3]==0x00 &&
               b[i+8]==0xf0 && b[i+9]==0x01 && b[i+10]==0x00 && b[i+11]==0x10;
    }
    // PCM-likeness: mean |sample| and mean |delta| for s16be
    static string Pcm(byte[] b, int off, int len) {
        long sa=0, sd=0, n=0; int prev=0; bool first=true;
        for (int i=off; i+1<off+len && i+1<b.Length; i+=2) {
            int s=(short)((b[i]<<8)|b[i+1]);
            sa += s<0?-s:s;
            if(!first){int d=s-prev; sd+=d<0?-d:d;}
            prev=s; first=false; n++;
        }
        if(n<64) return "n/a";
        double ma=(double)sa/n, md=(double)sd/(n-1);
        string verdict = ma<2000 ? "SILENCIO/bajo" : (md < ma ? "PCM-real" : "RUIDO/comprimido");
        return string.Format("|s|~{0:F0} |d|~{1:F0} => {2}", ma, md, verdict);
    }
    public static string Run(string img, long start, int windowMB) {
        var sb = new StringBuilder();
        int W = windowMB*1024*1024;
        byte[] b = new byte[W];
        using (var fs = File.OpenRead(img)) { fs.Seek(start, SeekOrigin.Begin); int got=fs.Read(b,0,W); if(got<W) Array.Resize(ref b, got); }
        // locate rtmd blocks (runs of packets at 19456)
        var blocks = new System.Collections.Generic.List<long[]>(); // start,count
        int PKT=19456; int i=0;
        while (i+12 <= b.Length) {
            if (IsRtmd(b,i)) {
                int cnt=0; long p=i;
                while (p+12<=b.Length && IsRtmd(b,(int)p)) { cnt++; p+=PKT; }
                blocks.Add(new long[]{i,cnt}); i=(int)(i+(long)cnt*PKT);
            } else i++;
            if (blocks.Count>=8) break;
        }
        sb.AppendLine("bloques rtmd hallados: "+blocks.Count+" (offsets relativos al inicio del clip)");
        for (int k=0;k<blocks.Count;k++){
            long bs=blocks[k][0], bc=blocks[k][1];
            long videoStart=bs+bc*PKT;
            long nextRtmd = (k+1<blocks.Count)? blocks[k+1][0] : -1;
            sb.Append(string.Format("GOP {0}: rtmd@{1} x{2}pk (={3}KB) video@{4}", k, bs, bc, bc*PKT/1024, videoStart));
            if (nextRtmd>0) {
                long span = nextRtmd - videoStart;
                // AUD HEVC marker: 00 00 00 03 46  ; H264: 00 00 00 02 09
                int auds=0; long lastAud=-1;
                for (long j=videoStart; j+5<nextRtmd && j+5<b.Length; j++){
                    if(b[(int)j]==0&&b[(int)j+1]==0&&b[(int)j+2]==0&&((b[(int)j+3]==3&&b[(int)j+4]==0x46)||(b[(int)j+3]==2&&b[(int)j+4]==0x09))){auds++; lastAud=j;}
                }
                sb.Append(string.Format(" | span_a_next_rtmd={0}KB AUDs={1}", span/1024, auds));
                // candidate audio = last 192192 bytes before next rtmd (ref chunk size)
                int audSz=192192;
                if (nextRtmd-audSz>=0 && nextRtmd<=b.Length) {
                    sb.Append(" | zona_audio(ult192KB): "+Pcm(b,(int)(nextRtmd-audSz),audSz));
                }
                // also check the 384KB variant (4ch)
                if (nextRtmd-384384>=0) {
                    sb.Append(" | (ult384KB): "+Pcm(b,(int)(nextRtmd-384384),384384));
                }
            }
            sb.AppendLine();
        }
        return sb.ToString();
    }
}
'@
Write-Output "===== $Label (start=0x$($Start.ToString('x')))"
[Diag]::Run($Img, $Start, 60)
