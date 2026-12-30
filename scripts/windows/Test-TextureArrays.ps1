# Runs a CPU-only test of render.cpp's texture-array allocation, copy, cache and cleanup.
# No display or game assets required. Accepts clang++ or g++ with C++20 and stdin support.
[CmdletBinding()]
param(
    [string]$SourceRoot = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path,
    [string]$Compiler = 'clang++'
)
$ErrorActionPreference = 'Stop'
$R = Join-Path $SourceRoot 'Sly3-Release'
$WORK = [IO.Path]::GetTempPath()
$Compiler = (Get-Command -Name $Compiler -CommandType Application | Select-Object -First 1).Source
$oldPath = $env:PATH
try {
    $env:PATH = (Split-Path -Parent $Compiler) + [IO.Path]::PathSeparator + $env:PATH
$source = Get-Content -Raw -LiteralPath "$R\render.cpp"
$start = $source.IndexOf('struct TEXPAGE {')
$end = $source.IndexOf('// (perf-3, g_fGlobBindless)', $start)
$extract = $source.Substring($start, $end-$start)
$start = $source.IndexOf('for (const TEXPAGE& page : s_atexpage)')
$end = $source.IndexOf('++s_genArray;', $start)
$reset = $source.Substring($start, $end-$start) + '++s_genArray;'
$program = @'
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <unordered_map>
#include <algorithm>
#include <deque>
#include <vector>
using GLenum=unsigned; using GLuint=unsigned; using GLint=int;
enum { GL_NO_ERROR=0, GL_MAX_ARRAY_TEXTURE_LAYERS, GL_TEXTURE_2D_ARRAY, GL_RGBA8, GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL };
enum Fault { OK, GEN, ZERO, ALLOC, COPY } fault=OK;
std::vector<GLuint> deleted, s_atexFreed;
std::deque<GLenum> errors;
GLuint nextId=100, s_texWhite=1;
int errPoll=0, nCopies=0, nAlloc=0;
GLenum glGetError(){ ++errPoll; if(errors.empty())return 0; auto e=errors.front(); errors.pop_front();return e; }
void glGetIntegerv(GLenum, GLint* c){*c=32;}
void glGenTextures(int, GLuint* t){if(fault==GEN) errors.push_back(0x505); if(fault!=GEN&&fault!=ZERO)*t=nextId++;}
void glDeleteTextures(int count, const GLuint* t){assert(count==1&&*t);deleted.push_back(*t);}
void glBindTexture(GLenum,GLuint){}
void glTexParameteri(GLenum,GLenum,GLint){}
void glTexStorage3D(GLenum,GLint,GLenum,GLint,GLint,GLint){++nAlloc;if(fault==ALLOC)errors.push_back(0x505);}
void glCopyImageSubData(GLuint,GLenum,int,int,int,int,GLuint,GLenum,int,int,int,int,int,int,int){++nCopies;if(fault==COPY)errors.push_back(0x502);}
'@
$program += [Environment]::NewLine + $extract + [Environment]::NewLine + 'void reset(){' + $reset + '}' + [Environment]::NewLine
$program += @'
int main(){
    auto stock=[](GLuint tex){s_mptexsize[tex]={128,128};};
    assert(LayerRefOfTex(1)==LAYERREF_NONE && errPoll==0);
    stock(2);
    errors={0x501,0x502};
    assert(LayerRefOfTex(2)==0u && errors.empty());
    assert(s_atexpage.size()==1 && s_atexpage[0].cused==1);
    int prior=errPoll;
    for(int i=0;i<10000;++i)assert(LayerRefOfTex(2)==0u);
    assert(errPoll==prior && nCopies==1 && nAlloc==1);
    stock(3);assert(LayerRefOfTex(3)==1u && s_atexpage[0].cused==2);
    fault=COPY; stock(4);
    assert(LayerRefOfTex(4)==LAYERREF_NONE && s_atexpage.size()==1 && s_atexpage[0].cused==2 && deleted.empty());
    prior=errPoll;stock(5);
    assert(LayerRefOfTex(5)==LAYERREF_NONE && LayerRefOfTex(2)==0u && LayerRefOfTex(3)==1u && errPoll==prior);
    reset();
    assert(s_atexFreed.size()==1 && s_atexFreed[0]==100 && s_mptexlayer.empty() && s_atexpage.empty() && !s_fArrayUploadsBlocked);
    for(auto stage:{GEN,ZERO,ALLOC,COPY}) {
        fault=stage;stock(6);
        const auto d=deleted.size(); const auto t=nextId;
        assert(LayerRefOfTex(6)==LAYERREF_NONE && s_atexpage.empty() && errors.empty() && s_mptexlayer.at(6)==LAYERREF_NONE);
        assert(deleted.size()==d+(stage==GEN||stage==ZERO?0:1));
        if(deleted.size()>d)assert(deleted.back()==t);
        reset();assert(s_atexFreed.size()==1);
    }
    fault=OK;stock(6);
    assert(LayerRefOfTex(6)==0 && s_atexpage.size()==1);
    s_mptexsize[7]={256,128};assert(LayerRefOfTex(7)==(1u<<16));
    auto tex1=s_atexpage[0].tex,tex2=s_atexpage[1].tex;
    reset();
    assert(s_atexFreed.size()==3 && s_atexFreed[1]==tex1 && s_atexFreed[2]==tex2);
    puts("PASS: stale errors, 10000 cache hits with 0 polls, zero/error texture name, storage error, failed copies on fresh and populated pages, normal two-page reuse, cleanup and retry");
}
'@
$binary = Join-Path $WORK ("texture-arrays-" + [guid]::NewGuid().ToString("N") + $(if ($IsWindows -or $env:OS -eq "Windows_NT") {".exe"} else {""}))
try {
    $program | & $compiler -std=c++20 -x c++ - -o $binary
    if($LASTEXITCODE -ne 0){throw "compile exit $LASTEXITCODE"}
    & $binary
    if($LASTEXITCODE -ne 0){throw "test exit $LASTEXITCODE"}
} finally {if(Test-Path -LiteralPath $binary){Remove-Item -LiteralPath $binary}}
} finally {
    $env:PATH = $oldPath
}
