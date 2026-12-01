#include "matcher.hpp"
#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <limits>
#include <stdexcept>
namespace sfx {
using Raw=std::array<float,fftSize/2>;
using Frames=std::array<Raw,slices>;
static float dot(const Spectrum& a,const Spectrum& b){float s=0;for(size_t i=0;i<a.size();++i)s+=a[i]*b[i];return s;}
static Raw fft(const std::vector<float>& a,size_t start,size_t len){
    std::array<std::complex<float>,fftSize> x{};
    len=std::min({len,size_t(fftSize),a.size()>start?a.size()-start:0});
    Raw p{};if(!len)return p;
    for(size_t i=0;i<len;++i){float w=.5f-.5f*std::cos(2.f*std::numbers::pi_v<float>*(i+.5f)/len);x[i]=a[start+i]*w;}
    for(unsigned i=1,j=0;i<fftSize;++i){unsigned b=fftSize>>1;for(;j&b;b>>=1)j^=b;j^=b;if(i<j)std::swap(x[i],x[j]);}
    for(unsigned n=2;n<=fftSize;n<<=1){auto w=std::polar(1.f,-2.f*std::numbers::pi_v<float>/n);for(unsigned i=0;i<fftSize;i+=n){std::complex<float> u(1,0);for(unsigned j=0;j<n/2;++j){auto p=x[i+j],q=u*x[i+j+n/2];x[i+j]=p+q;x[i+j+n/2]=p-q;u*=w;}}}
    for(int k=1;k<fftSize/2;++k)p[k]=std::norm(x[k])/(float(len)*len);
    return p;
}
static Frames frames(const std::vector<float>& a,size_t start,size_t len){
    return {fft(a,start,len),fft(a,start,len/2),fft(a,start+len/2,len-len/2)};
}
static Spectrum transform(const Frames& raw,int pitch){
    Spectrum v{};float ratio=std::exp2(pitch/12.f);
    static const float scale=(bands-1)/std::log1p((fftSize/2-1)/3.f);
    for(int s=0;s<slices;++s){
        for(int k=1;k<fftSize/2;++k){
            float f=k*ratio;if(f>=fftSize/2)break;
            float b=scale*std::log1p(f/3.f);
            int i=std::clamp(int(b),0,bands-1);float w=b-i;
            float power=raw[s][k]*(s==0?1.f:.65f);
            v[s*bands+i]+=power*(1-w);if(i+1<bands)v[s*bands+i+1]+=power*w;
        }
    }
    // Fit spectral energy rather than adding magnitudes as if phases aligned.
    return v;
}
Spectrum spectrum(const std::vector<float>& a,size_t start,size_t len){return transform(frames(a,start,len),0);}
void addAtoms(std::vector<Atom>& bank,int id,const std::vector<float>& a,int frameMs){
    size_t n=rate*frameMs/1000;if(!n||a.size()<n)return;
    size_t hop=std::max<size_t>(1,n/2),count=(a.size()-n)/hop+1;
    size_t stride=std::max<size_t>(1,(count+15)/16);
    for(size_t k=0;k<count;k+=stride){
        auto start=k*hop;auto raw=frames(a,start,n);
        for(int pitch=-12;pitch<=12;pitch+=2){
            auto spec=transform(raw,pitch);float norm=dot(spec,spec);if(norm<1e-12f)continue;
            if(bank.size()>=160000)throw std::runtime_error("SFX index too large for this device. Reduce local library or analysis quality.");
            bank.push_back({id,int(start*1000/rate),int((start+n)*1000/rate),pitch,spec,norm});
        }
    }
}
Result match(const std::vector<float>& a,const std::vector<Atom>& bank,int frameMs,int layers,int budget,int overlapMs,float headroom,float continuity){
    Result out;double total=0,error=0;size_t n=rate*frameMs/1000;if(!n||bank.empty())return out;
    overlapMs=std::clamp(overlapMs,0,frameMs/3); const size_t hop=std::max<size_t>(1,n-size_t(rate*overlapMs/1000));
    std::vector<size_t> previous;
    for(size_t p=0;p<a.size();p+=hop){
        auto target=spectrum(a,p,std::min(n,a.size()-p));auto residual=target;float initial=dot(target,target);total+=initial;
        if(initial>1e-12f){
            std::vector<size_t> chosen;std::vector<float> gains;
            for(int j=0;j<layers;++j){
                size_t best=bank.size();float gain=0,improve=0;
                for(size_t i=0;i<bank.size();++i){auto& b=bank[i];
                    if(std::find(chosen.begin(),chosen.end(),i)!=chosen.end())continue;
                    float d=dot(residual,b.spec);if(d<=0)continue;
                    float g=std::clamp(d/b.norm,0.f,1.f);float q=2*g*d-g*g*b.norm;
                    float preference=1.f; for(auto pi:previous){auto& old=bank[pi];if(old.id==b.id && old.pitch==b.pitch && std::abs(b.startMs-old.startMs-(frameMs-overlapMs))<=frameMs/2){preference+=continuity;break;}}
                    if(q*preference>improve){improve=q*preference;gain=g;best=i;}
                }
                if(best==bank.size()||gain<.0004f||improve<initial*.0008f)break;
                chosen.push_back(best);gains.push_back(gain);
                for(size_t z=0;z<residual.size();++z)residual[z]-=gain*bank[best].spec[z];
                // Refit gains of all selected sounds jointly with non-negative coordinate descent.
                for(int pass=0;pass<2;++pass)for(size_t c=0;c<chosen.size();++c){
                    auto& b=bank[chosen[c]];float old=gains[c],next=std::clamp(old+dot(residual,b.spec)/b.norm,0.f,1.f);
                    for(size_t z=0;z<residual.size();++z)residual[z]-=(next-old)*b.spec[z];gains[c]=next;
                }
                if(dot(residual,residual)<initial*.005f)break;
            }
            float sum=0;for(float g:gains)if(g>=.0004f)sum+=std::sqrt(g);float scale=std::clamp(headroom,.1f,1.f)/std::max(1.f,sum/1.6f);
            int lane=0;for(size_t j=0;j<chosen.size();++j){
                if(gains[j]<.0004f)continue;if(budget>0&&int(out.events.size())>=budget){out.capped=true;return out;}
                auto& b=bank[chosen[j]];int duration=std::min(b.endMs-b.startMs,int((a.size()-p)*1000/rate));if(duration<=0)continue;
                int fade=std::min(overlapMs,duration/2);out.events.push_back({b.id,int(p*1000/rate),b.startMs,b.startMs+duration,lane++,b.pitch,fade,fade,std::sqrt(gains[j])*scale});
            }
            previous=std::move(chosen);
        }else previous.clear();
        error+=dot(residual,residual);
    }
    out.fit=total>0?std::clamp(1-error/total,0.,1.):1.;return out;
}
}
