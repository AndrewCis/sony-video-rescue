param([string]$Img="C:\work\untrunc-master\testbed\carving\flashE.img",[long]$Start,[int]$MB=300,[string]$Label)
Add-Type -TypeDefinition @'
using System;
using System.IO;
using System.Text;
using System.Collections.Generic;
public static class FindAudio {
    // classify a block: zeros / pcm_be / pcm_le / video-noise
    static string Cls(byte[] b, int off, int len) {
        long zeros=0, saBE=0, sdBE=0, sdLE=0, n=0; int pBE=0, pLE=0; bool first=true;
        for (int i=off; i+1<off+len && i+1<b.Length; i+=2) {
            if (b[i]==0 && b[i+1]==0) zeros++;
            int sBE=(short)((b[i]<<8)|b[i+1]);
            int sLE=(short)((b[i+1]<<8)|b[i]);
            saBE += sBE<0?-sBE:sBE;
            if(!first){ int dB=sBE-pBE; sdBE+=dB<0?-dB:dB; int dL=sLE-pLE; sdLE+=dL<0?-dL:dL; }
            pBE=sBE; pLE=sLE; first=false; n++;
        }
        if(n<64) return "?";
        double zp=100.0*zeros/n, ma=(double)saBE/n;
        if(zp>90) return "CEROS";
        if(ma<300) return "casi-cero";
        double rBE = ma>0? (double)sdBE/(n-1)/ma : 9;
        // for LE ratio we need mean|LE amplitude|; approximate with same ma scale is wrong, compute separately
        long saLE=0; for (int i=off;i+1<off+len && i+1<b.Length;i+=2){int sLE=(short)((b[i+1]<<8)|b[i]); saLE+=sLE<0?-sLE:sLE;}
        double maLE=(double)saLE/n; double rLE = maLE>0? (double)sdLE/(n-1)/maLE : 9;
        if (rBE < 0.92) return "PCM_be";
        if (rLE < 0.92) return "PCM_le";
        return "video/ruido";
    }
    public static string Run(string img, long start, int mb) {
        var sb=new StringBuilder();
        long total=(long)mb*1024*1024;
        int BLK=16384;
        var counts=new Dictionary<string,long>();
        byte[] buf=new byte[64*1024*1024];
        long pos=0; string run=""; long runStart=0; int runs=0;
        using(var fs=File.OpenRead(img)){
            fs.Seek(start,SeekOrigin.Begin);
            while(pos<total){
                int want=(int)Math.Min(buf.Length, total-pos);
                int got=fs.Read(buf,0,want); if(got<=0)break;
                for(int o=0;o+BLK<=got;o+=BLK){
                    string c=Cls(buf,o,BLK);
                    if(!counts.ContainsKey(c))counts[c]=0; counts[c]++;
                    if(c!=run){
                        if(run!="" && runs<80){ sb.AppendLine(string.Format("  [{0,7}KB..{1,7}KB] {2}",runStart/1024,(pos+o)/1024,run)); runs++; }
                        run=c; runStart=pos+o;
                    }
                }
                pos+=got;
            }
        }
        if(run!="" && runs<80) sb.AppendLine(string.Format("  [{0,7}KB..{1,7}KB] {2}",runStart/1024,pos/1024,run));
        sb.AppendLine("--- totales (bloques de 16KB):");
        foreach(var kv in counts) sb.AppendLine(string.Format("  {0,-12} {1,8} bloques = {2} MB", kv.Key, kv.Value, kv.Value*BLK/1024/1024));
        return sb.ToString();
    }
}
'@
Write-Output "===== $Label (start=0x$($Start.ToString('x')), $MB MB)"
[FindAudio]::Run($Img,$Start,$MB)
