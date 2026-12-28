# adu <spv lama> <spv baru>: jalankan kedua vertex shader dengan masukan acak yang sama, bandingkan semua keluaran bit per bit
import re,sys,subprocess,os
os.chdir('/home/claude/sim/gx'); exec(open('conv.py').read().split("h=sys.argv[1]")[0])
def one(f,ns):
    s=subprocess.run(['/home/claude/sim/sx/x',f],capture_output=True,text=True).stdout
    s=re.sub(r'out gl_PerVertex\s*\{[^}]*\};','',s); s=re.sub(r'layout\([^)]*\) flat out','layout(location=0) out',s)
    ins=re.findall(r'layout\([^)]*\) in (\w+) (\w+);',s); outs=re.findall(r'layout\([^)]*\) out (\w+) (\w+);',s)
    banks=re.findall(r'^(?:vec4|bool|int|float|vec2|uint) (\w+)(?:\[\d+\])?;',s,flags=re.M)
    s=re.sub(r'(float fetchMemory(?:Word)?\(int \w+\)\s*\{)',r'\1 nword++;',s); s=re.sub(r'(vec4 fetchMemoryRow\(int \w+\)\s*\{)',r'\1 nrow++;',s)
    s=re.sub(r'\b(uvec[234]|ivec[23])\(',r'mk\1(',s)
    n=sum(int(x) for x in re.findall(r'vec4 buffer\d+\[(\d+)\];',s))
    t=conv(s,ns,''); t=t[:t.index('static int go(')]+'}\n'
    t=t.replace('static vec4 gl_FragCoord;','static vec4 gl_Position; static float gl_PointSize; static long nword,nrow; static vec4 gl_FragCoord;',1)
    return t,ins,outs,banks,n
a,ins,outs,ba,n=one(sys.argv[1],'A'); b,_,_,bb,n2=one(sys.argv[2],'B'); assert n==n2
setin=''.join(f'{{float q[4];'+('for(auto&v:q)v=rnd();' if ty.startswith('vec') or ty=='float' else ('unsigned w[4];for(auto&v:w)v=ru()%%(t%%4==3?65536:%d);memcpy(q,w,16);'%(65536 if 'Ind' not in nm else 24)))+f'memcpy(&A::{nm},q,sizeof A::{nm});memcpy(&B::{nm},q,sizeof B::{nm});}}' for ty,nm in ins)
clr=''.join(f'memset(&A::{x},0,sizeof A::{x});' for x in ba)+''.join(f'memset(&B::{x},0,sizeof B::{x});' for x in bb)
cmp=''.join(f'bad+=diff(&A::{nm},&B::{nm},{ {"vec2":2,"vec3":3,"vec4":4,"float":1}[ty]});' for ty,nm in outs)+'bad+=diff(&A::gl_Position,&B::gl_Position,4);'
main='''
static unsigned long long S=88172645463325252ull; static unsigned ru(){S^=S<<13;S^=S>>7;S^=S<<17;return S>>11;} static float rnd(){return ru()/4294967296.0*4-2;}
static int diff(void*x,void*y,int n){float a[4],b[4];memcpy(a,x,n*4);memcpy(b,y,n*4);int d=0;for(int i=0;i<n;i++)d+=memcmp(a+i,b+i,4)&&!(a[i]!=a[i]&&b[i]!=b[i]);return d;}
int main(){long bad=0,val=0;int N=20000;for(int t=0;t<N;t++){float*u=(float*)&A::vertexData;for(int i=0;i<%d;i++)u[i]=rnd();memcpy(&B::vertexData,u,sizeof B::vertexData);
memset(&A::renderVertInfo,0,sizeof A::renderVertInfo);A::renderVertInfo.viewport_flag=1;A::renderVertInfo.z_scale=.5f;A::renderVertInfo.z_offset=.5f;A::renderVertInfo.screen_width=960;A::renderVertInfo.screen_height=544;memcpy(&B::renderVertInfo,&A::renderVertInfo,sizeof B::renderVertInfo);
%s%sA::run();B::run();%s val+=A::gl_Position.x==A::gl_Position.x&&A::gl_Position.x!=0;}
printf("beda=%%ld dari %%d titik, posisi sah=%%ld | lama: kata/titik=%%.0f | baru: baris/titik=%%.0f, jatuh ke jalur lama=%%.0f\\n",bad,N,val,A::nword/(double)N,B::nrow/(double)N,B::nword/(double)N);}
'''%(n*4,setin,clr,cmp)
extra='''typedef unsigned uvec2_ __attribute__((ext_vector_type(2)));
'''
c='/tmp/adu.cpp'; open(c,'w').write('#include "/home/claude/sim/gx/sh.h"\n'+open('/tmp/uv.h').read()+a+b+main)
r=subprocess.run(['clang++','-std=c++20','-O1','-w','-mf16c','-mfma','-ffp-contract=off',c,'-o','/tmp/adu'],capture_output=True,text=True)
print(sys.argv[1][-68:-60], '\n'.join([l for l in r.stderr.split('\n') if 'error' in l][:6]) if r.returncode else subprocess.run(['/tmp/adu'],capture_output=True,text=True).stdout.strip())
