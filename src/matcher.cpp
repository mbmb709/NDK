#include "matcher.hpp"
#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <numeric>
#include <limits>
namespace sfx {
static float dot(const Spectrum& a,const Spectrum& b) {float x=0; for(int i=0;i<bands;++i)x+=a[i]*b[i];return x;}
Spectrum spectrum(const std::vector<float>& audio,size_t start,size_t length){
    std::array<std::complex<float>,fftSize> a{};
    length=std::min(length,audio.size()>start?audio.size()-start:0);
    Spectrum power{}; int windows=0;
    for(size_t off=0;off<length;off+=fftSize/2){
        a.fill({}); size_t n=std::min<size_t>(fftSize,length-off);
        for(size_t i=0;i<n;++i){float w=0.5f-0.5f*std::cos(2.f*std::numbers::pi_v<float>*(i+0.5f)/n);a[i]=audio[start+off+i]*w;}
        for(unsigned i=1,j=0;i<fftSize;++i){unsigned bit=fftSize>>1;for(;j&bit;bit>>=1)j^=bit;j^=bit;if(i<j)std::swap(a[i],a[j]);}
        for(unsigned len=2;len<=fftSize;len<<=1){auto w=std::polar(1.f,-2.f*std::numbers::pi_v<float>/len);for(unsigned i=0;i<fftSize;i+=len){std::complex<float> u(1,0);for(unsigned j=0;j<len/2;++j){auto p=a[i+j],q=u*a[i+j+len/2];a[i+j]=p+q;a[i+j+len/2]=p-q;u*=w;}}}
        for(int k=1;k<fftSize/2;++k){int b=std::min(bands-1,int((bands-1)*std::log1p(k/3.f)/std::log1p((fftSize/2-1)/3.f)));power[b]+=std::norm(a[k])/(fftSize*fftSize);}
        ++windows; if(off+fftSize>=length)break;
    }
    if(windows)for(auto& x:power)x=std::sqrt(x/windows);
    return power;
}
void addAtoms(std::vector<Atom>& bank,int id,const std::vector<float>& audio,int frameMs){
    const size_t n=rate*frameMs/1000; if(!n||audio.empty())return;
    size_t count=(audio.size()+n-1)/n, step=std::max<size_t>(1,(count+15)/16);
    for(size_t f=0;f<count;f+=step){size_t p=f*n, len=std::min(n,audio.size()-p);if(len<rate/100)continue;
        auto spec=spectrum(audio,p,len);float norm=dot(spec,spec);if(norm<1e-8f)continue;
        bank.push_back({id,int(p*1000/rate),int((p+len)*1000/rate),spec,norm});
    }
}
Result match(const std::vector<float>& audio,const std::vector<Atom>& bank,int frameMs,int layers,int budget){
    Result out; double orig=0,err=0; size_t n=rate*frameMs/1000; if(!n||bank.empty())return out;
    for(size_t p=0;p<audio.size();p+=n){auto residual=spectrum(audio,p,n);float initial=dot(residual,residual);orig+=initial;
        if(initial>1e-7f){std::vector<size_t> used;for(int layer=0;layer<layers;++layer){
            size_t best=bank.size();float gain=0, improvement=0;
            for(size_t i=0;i<bank.size();++i){auto& a=bank[i];if(std::find(used.begin(),used.end(),i)!=used.end())continue;
                float d=dot(residual,a.spec);if(d<=0)continue;float g=std::min(1.f,d/a.norm);float score=2*g*d-g*g*a.norm;
                if(score>improvement){improvement=score;best=i;gain=g;}}
            if(best==bank.size()||gain<.015f||improvement<initial*.005f)break;
            if(budget>0 && int(out.events.size())>=budget){out.capped=true;return out;}
            auto& a=bank[best];int duration=std::min(a.endMs-a.startMs,int((audio.size()-p)*1000/rate));if(duration<=0)break;
            out.events.push_back({a.id,int(p*1000/rate),a.startMs,a.startMs+duration,layer,gain});used.push_back(best);
            for(int i=0;i<bands;++i)residual[i]-=gain*a.spec[i];
            if(dot(residual,residual)<initial*.025f)break;
        }}err+=dot(residual,residual);
    }
    out.fit=orig>0?std::clamp(1-err/orig,0.,1.):1.;return out;
}
}
