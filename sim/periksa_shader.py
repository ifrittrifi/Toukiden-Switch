import re,sys,subprocess,glob,os
sys.path.insert(0,'.')
src=open('conv.py').read().split("h=sys.argv[1]")[0]; exec(src)
def run(h,f):
    s=subprocess.run(['/home/claude/sim/sx/x',f],capture_output=True,text=True).stdout
    if 'gl_Position' not in s or 'ktglInput_vtxPos' not in s: return None
    m=re.search(r'buffer vertexDataType\s*\{(.*?)\}',s,re.S)
    if not m: return None
    mem=re.findall(r'vec4 (buffer(\d+))\[(\d+)\];',m[1])
    a=re.search(r'vec4 (_\d+) = ktglInput_vtxPos;\s*\1\.w = 1\.0;\s*pa\[(\d+)\] = \1;',s)
    if not a: a=re.search(r'()pa\[(\d+)\] = [^;]*ktglInput_vtxPos[^;]*;',s)
    if not mem or not a: return 'bentuk lain %r %r'%(mem,bool(a))
    s=re.sub(r'out gl_PerVertex\s*\{[^}]*\};','',s)
    s=re.sub(r'layout\([^)]*\) flat out','layout(location=0) out',s)
    t=conv(s,'A',h); t=t[:t.index('static int go(')]+'}'
    ins=re.findall(r'layout\([^)]*\) in (\w+) (\w+);',s)
    fill=''.join(f'for(int j=0;j<4;j++)((float*)&A::{n})[j]=rnd();' for ty,n in ins if ty=='vec4')
    n=sum(int(x[2]) for x in mem)
    main='''
static unsigned long long S=88172645463325252ull; static float rnd(){S^=S<<13;S^=S>>7;S^=S<<17;return (float)((S>>11)*(1.0/9007199254740992.0)*4-2);}
int main(){ const int N=%d; bool ok[64]; for(auto&o:ok)o=true;
 for(int t=0;t<3000;t++){ float*u=(float*)&A::vertexData; for(int i=0;i<N*4;i++)u[i]=rnd(); memset(&A::renderVertInfo,0,sizeof A::renderVertInfo); A::renderVertInfo.viewport_flag=1; A::renderVertInfo.z_scale=.5f;A::renderVertInfo.z_offset=.5f;A::renderVertInfo.screen_width=960;A::renderVertInfo.screen_height=544;
 %s
 float px=((float*)&A::ktglInput_vtxPos)[0],py=((float*)&A::ktglInput_vtxPos)[1],pz=((float*)&A::ktglInput_vtxPos)[2]; ((float*)&A::ktglInput_vtxPos)[3]=1; memset(A::pa,0,sizeof A::pa);memset(A::sa,0,sizeof A::sa);memset(A::r,0,sizeof A::r);memset(A::outs,0,sizeof A::outs);
 A::run(); float g[4]={A::gl_Position.x,A::gl_Position.y,0,A::gl_Position.w};
 for(int k=0;k+4<=N;k++) for(int c=0;c<4;c++){ if(c==2)continue; float e=u[k*4+c]*px+u[k*4+4+c]*py+u[k*4+8+c]*pz+u[k*4+12+c]; if(!(fabsf(e-g[c])<=2e-5f*(1+fabsf(e))+1e-5f)) ok[k]=false; } }
 for(int k=0;k+4<=N;k++) if(ok[k]) printf("%%d ",k); puts(""); }
'''%(n,fill)
    c=f'/tmp/v_{h}.cpp'; t=t.replace('namespace A{ using namespace sh; static vec4 gl_FragCoord;','namespace A{ using namespace sh; static vec4 gl_Position; static vec4 gl_FragCoord;')
    open(c,'w').write('#include "/home/claude/sim/gx/sh.h"\n'+t+main)
    r=subprocess.run(['clang++','-std=c++20','-O1','-w','-mf16c','-mfma','-ffp-contract=off',c,'-o',c[:-4]],capture_output=True,text=True)
    if r.returncode: return 'GAGAL '+[l for l in r.stderr.split('\n') if 'error' in l][0][:160]
    o=subprocess.run([c[:-4]],capture_output=True,text=True).stdout.split(); os.remove(c); os.remove(c[:-4])
    if not o: return 'bukan M*pos'
    k=int(o[0]); 
    for nm,ix,ln in mem:
        if k+4<=int(ln): return ('OK',int(ix),k,int(a[2]))
        k-=int(ln)
    return 'lintas buffer'
fs={}
for f in glob.glob('/home/claude/kota/Toukiden2-Switch/shaders/PCSE00940/eboot.bin/*.spv')+glob.glob('/home/claude/simk/game/**/eboot.bin/*.spv',recursive=True):
    fs[re.search(r'([0-9a-f]{64})',f)[1]]=f
import collections; C=collections.Counter(); T=[]
for h,f in sorted(fs.items()):
    r=run(h[:12],f)
    if r is None: continue
    if r[0]=='OK': T.append((h[:16],)+r[1:]); C['OK']+=1
    else: C[str(r)[:40]]+=1; print(h[:8],r)
print(C); print(collections.Counter(t[1:] for t in T))
open('/home/claude/simk/tabel.txt','w').write('\n'.join('%s %d %d %d'%t for t in T))
