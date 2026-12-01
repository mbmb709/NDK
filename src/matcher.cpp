#include "matcher.hpp"
#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <limits>
#include <stdexcept>
#include <map>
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
            float hz=f*rate/fftSize;float perceptual=1.f+std::min(12.f,hz/180.f);float power=raw[s][k]*(s==0?1.f:.65f)*perceptual;
            v[s*bands+i]+=power*(1-w);if(i+1<bands)v[s*bands+i+1]+=power*w;
        }
    }
    // Fit spectral energy rather than adding magnitudes as if phases aligned.
    return v;
}
Spectrum spectrum(const std::vector<float>& a,size_t start,size_t len){return transform(frames(a,start,len),0);}
static float wdot(const Wave& a,const Wave& b){float s=0;for(size_t i=0;i<a.size();++i)s+=a[i]*b[i];return s;}
static float sample(const std::vector<float>& a,double p){
 if(p<0||p>=double(a.size()))return 0;
 auto i=size_t(p);float f=float(p-i);
 return a[i]*(1-f)+(i+1<a.size()?a[i+1]:0.f)*f;
}
static float envelope(size_t i,size_t n,size_t fade){
 if(!fade)return 1.f;
 return std::min({1.f,float(i+1)/fade,float(n-i)/fade});
}
static Wave wave(const std::vector<float>& a,size_t start,size_t len){
 Wave out{};if(!len)return out;
 for(size_t j=0;j<out.size();++j){size_t lo=start+j*len/out.size(),hi=start+(j+1)*len/out.size();float s=0;size_t count=0;
 for(size_t k=lo;k<hi&&k<a.size();++k){s+=a[k];++count;}out[j]=count?s/count:0.f;}
 return out;
}
static void emphasize(std::vector<float>& x){
 float last=0;
 for(auto& v:x){float now=v;v=now-.86f*last;last=now;}
}
static std::vector<float> grain(const std::vector<float>& a,int startMs,int durationMs,float speed,int fadeMs){
 size_t n=size_t(rate)*durationMs/1000;std::vector<float> out(n);double start=double(startMs)*rate/1000;
 size_t fade=size_t(rate)*fadeMs/1000;
 for(size_t j=0;j<n;++j)out[j]=sample(a,start+j*speed)*envelope(j,n,fade);
 return out;
}
void addAtoms(std::vector<Atom>& bank,int id,const std::vector<float>& a,int frameMs,int overlapMs,const Speeds& speeds){
 if(a.empty()||frameMs<=0)return;int duration=int(a.size()*1000/rate);int fade=std::clamp(overlapMs,0,frameMs/2);auto source=std::make_shared<const std::vector<float>>(a);
 for(int pi=0;pi<13;++pi){
  float speed=speeds[pi];if(!std::isfinite(speed)||speed<.25f||speed>4.f)continue;
  int sourceMs=std::max(1,int(std::lround(frameMs*speed)));if(duration<sourceMs)continue;
  int hop=std::max(4,frameMs/3);int available=duration-sourceMs;
  int step=std::max(hop,(available+19)/20);
  for(int start=0;start<=available;start+=step){
   auto pcm=grain(a,start,frameMs,speed,fade);
   auto spec=spectrum(pcm,0,pcm.size());float norm=dot(spec,spec);auto w=wave(pcm,0,pcm.size());float wn=wdot(w,w);
   if(norm<1e-12f||wn<1e-8f)continue;
   if(bank.size()>=90000)throw std::runtime_error("SFX index exceeds the device memory safety limit. Use a smaller local library.");
   bank.push_back({id,start,start+sourceMs,2*pi-12,spec,norm,w,wn,speed,source});
  }
 }
}
Result match(const std::vector<float>& a,const std::vector<Atom>& bank,int frameMs,int layers,int budget,int overlapMs,float headroom,float continuity){
 Result out;size_t n=size_t(rate)*frameMs/1000;if(!n||bank.empty())return out;
 overlapMs=std::clamp(overlapMs,0,frameMs/2);// Stagger smaller groups: no single 48 ms clock for all voices.
 const size_t baseHop=std::max<size_t>(1,(n-size_t(rate)*overlapMs/1000)/2);
 const std::array<int,11> jitter{0,3,-4,2,-1,5,-3,1,-2,4,-5};
 // Maintain the actual low-rate overlap residual rather than fitting each frame in isolation.
 std::vector<float> mixed(a.size(),0.f);
 double total=0,error=0;std::vector<size_t> previous;
 size_t p=0,frameIndex=0;
 for(;p<a.size();){
  const size_t hop=std::max<size_t>(rate/100,int(baseHop)+jitter[frameIndex++%jitter.size()]*rate/1000);
  struct Advance { size_t& p;size_t hop;~Advance(){p+=hop;} } advance{p,hop};
  size_t len=std::min(n,a.size()-p);auto target=spectrum(a,p,len);std::vector<float> remain(n,0.f);for(size_t k=0;k<len;++k)remain[k]=a[p+k]-mixed[p+k];auto sr=spectrum(remain,0,n);emphasize(remain);auto wr=wave(remain,0,n);
  float initial=dot(sr,sr),winit=wdot(wr,wr);
  total+=winit;if(initial<1e-12f||winit<1e-7f){previous.clear();continue;}
  // Shortlist plausible timbres once, then optimize actual wave correlation and spectrum jointly.
  using Pair=std::pair<float,size_t>;std::vector<Pair> shortlist;shortlist.reserve(bank.size());
  for(size_t i=0;i<bank.size();++i){auto& b=bank[i];float q=dot(sr,b.spec)/std::sqrt(b.norm);
   if(q>0)shortlist.emplace_back(q,i);}
  size_t keep=std::min<size_t>(64,shortlist.size());
  if(keep<shortlist.size())std::nth_element(shortlist.begin(),shortlist.begin()+keep,shortlist.end(),[](auto& x,auto& y){return x.first>y.first;});
  shortlist.resize(keep);
  // Give quiet but audible frequency regions their own candidate quota.
  auto binFor=[](float hz){return std::clamp(int((bands-1)*std::log1p((hz*fftSize/rate)/3.f)/std::log1p((fftSize/2-1)/3.f)),0,bands-1);};
  std::array<int,5> edges{0,binFor(150),binFor(500),binFor(2000),bands};
  Spectrum weights{},targetMag{},spectralResidual{};
  float totalMag=0;for(size_t z=0;z<sr.size();++z)totalMag+=std::max(0.f,sr[z]);
  for(int band=0;band<4;++band){
   float energy=0;for(int s=0;s<slices;++s)for(int k=edges[band];k<edges[band+1];++k)energy+=sr[s*bands+k];
   const float priority[4]={.80f,1.f,1.15f,1.40f};
   float weight=priority[band]/std::sqrt(std::max({energy,totalMag*.018f,1e-12f}));
   for(int s=0;s<slices;++s)for(int k=edges[band];k<edges[band+1];++k){auto z=s*bands+k;weights[z]=weight;targetMag[z]=std::sqrt(std::max(0.f,sr[z]))*weight;}
   if(energy<totalMag*.002f)continue;
   std::vector<Pair> region;region.reserve(bank.size());
   for(size_t i=0;i<bank.size();++i){auto& x=bank[i];float d=0,norm=0;
    for(int s=0;s<slices;++s)for(int k=edges[band];k<edges[band+1];++k){auto z=s*bands+k;d+=sr[z]*x.spec[z];norm+=x.spec[z]*x.spec[z];}
    if(d>0&&norm>1e-14f)region.emplace_back(d/std::sqrt(norm),i);
   }
   size_t keepRegion=std::min<size_t>(32,region.size());if(keepRegion<region.size())std::nth_element(region.begin(),region.begin()+keepRegion,region.end(),[](auto& x,auto& y){return x.first>y.first;});
   for(size_t j=0;j<keepRegion;++j)if(std::none_of(shortlist.begin(),shortlist.end(),[&](auto& x){return x.second==region[j].second;}))shortlist.push_back(region[j]);
  }
  spectralResidual=targetMag;
  float specEnergy=std::max(dot(targetMag,targetMag),1e-8f);
  std::vector<size_t> chosen;std::vector<float> gains;std::vector<int> starts;
  struct Candidate{size_t index;int start;std::vector<float> pcm;float norm;Spectrum mag;float magNorm;};std::vector<Candidate> candidates;
  for(auto [unused,i]:shortlist){auto& b=bank[i];int duration=int(b.source->size()*1000/rate);int bestStart=b.startMs;float best=-1;std::vector<float> bestPcm;
   for(int shift=-3;shift<=3;++shift){int start=b.startMs+shift;if(start<0||start+b.endMs-b.startMs>duration)continue;auto pcm=grain(*b.source,start,frameMs,b.speed,overlapMs);emphasize(pcm);float d=0,norm=0;for(size_t k=0;k<len;k+=2){d+=remain[k]*pcm[k];norm+=pcm[k]*pcm[k];}float score=d>0?d*d/std::max(norm,1e-8f):0;if(score>best){best=score;bestStart=start;bestPcm=std::move(pcm);}}
   if(bestPcm.empty())continue;float norm=0;for(size_t k=0;k<len;++k)norm+=bestPcm[k]*bestPcm[k];if(norm>1e-7f){Spectrum mag{};for(size_t z=0;z<mag.size();++z)mag[z]=std::sqrt(std::max(0.f,b.spec[z]))*weights[z];float mn=dot(mag,mag);candidates.push_back({i,bestStart,std::move(bestPcm),norm,mag,mn});}
  }
  float frameEnergy=0;for(size_t k=0;k<len;++k)frameEnergy+=remain[k]*remain[k];
  const float waveWeight=.40f/std::max(frameEnergy,1e-8f),specWeight=.60f/specEnergy;
  std::vector<size_t> used;
  for(int j=0;j<layers;++j){
   size_t best=candidates.size();float bestGain=0,bestScore=0;
   for(size_t ci=0;ci<candidates.size();++ci){
    if(std::find(used.begin(),used.end(),ci)!=used.end())continue;auto& c=candidates[ci];auto& b=bank[c.index];
    float d=0;for(size_t k=0;k<len;++k)d+=remain[k]*c.pcm[k];
    float combined=waveWeight*d+specWeight*dot(spectralResidual,c.mag);float norm=waveWeight*c.norm+specWeight*c.magNorm;if(combined<=0||norm<=0)continue;float g=std::clamp(combined/norm,0.f,1.f);float q=2*g*combined-g*g*norm;
    for(auto k:previous){auto& old=bank[k];if(old.id==b.id&&old.pitch==b.pitch&&std::abs(c.start-old.startMs-int(baseHop*1000/rate*b.speed))<=frameMs/2){q*=1+continuity;break;}}
    if(q>bestScore){bestScore=q;bestGain=g;best=ci;}
   }
   if(best==candidates.size()||bestScore<.0004f||bestGain<.012f)break;
   auto& c=candidates[best];used.push_back(best);chosen.push_back(c.index);gains.push_back(bestGain);starts.push_back(c.start);
   for(size_t k=0;k<len;++k)remain[k]-=bestGain*c.pcm[k];for(size_t z=0;z<spectralResidual.size();++z)spectralResidual[z]-=bestGain*c.mag[z];
   for(int pass=0;pass<2;++pass)for(size_t u=0;u<used.size();++u){
    auto& x=candidates[used[u]];float d=0;for(size_t k=0;k<len;++k)d+=remain[k]*x.pcm[k];
    float combined=waveWeight*d+specWeight*dot(spectralResidual,x.mag);float norm=waveWeight*x.norm+specWeight*x.magNorm;float old=gains[u],next=std::clamp(old+combined/std::max(norm,1e-8f),0.f,1.f);gains[u]=next;
    for(size_t k=0;k<len;++k)remain[k]-=(next-old)*x.pcm[k];for(size_t z=0;z<spectralResidual.size();++z)spectralResidual[z]-=(next-old)*x.mag[z];
   }
  }
  for(size_t j=0;j<chosen.size();++j){
   if(gains[j]<.012f)continue;if(budget>0&&int(out.events.size())>=budget){out.capped=true;return out;}
   auto& b=bank[chosen[j]];int dur=std::min(frameMs,int(len*1000/rate));if(dur<1)continue;
   int sourceDuration=int(b.source->size()*1000/rate);int end=std::min(sourceDuration,starts[j]+std::max(1,int(std::lround(dur*b.speed))));
   int fade=std::min(overlapMs,dur/2);float g=gains[j];
   out.events.push_back({b.id,int(p*1000/rate),starts[j],end,int(j),b.pitch,fade,fade,g,b.speed,sourceDuration});
   renderEvent(mixed,*b.source,out.events.back());
  }
  previous=std::move(chosen);error+=wdot(wave(remain,0,n),wave(remain,0,n));
 }
 double e=0,d=0;for(size_t k=0;k<a.size();++k){e+=double(a[k])*a[k];double delta=a[k]-mixed[k];d+=delta*delta;}out.fit=e>0?std::clamp(1-d/e,0.,1.):1.;// Match the slow loudness envelope rather than leaving regular grain-level volume holes.
 const size_t block=rate/80;std::vector<float> ratios((a.size()+block-1)/block,1.f);
 for(size_t j=0;j<ratios.size();++j){size_t lo=j*block,hi=std::min(a.size(),lo+block);double x=0,y=0;for(size_t k=lo;k<hi;++k){x+=double(a[k])*a[k];y+=double(mixed[k])*mixed[k];}ratios[j]=std::clamp(float(std::sqrt((x+1e-6)/(y+1e-6))),.60f,1.55f);}
 auto raw=ratios;for(size_t j=0;j<ratios.size();++j){float s=0,w=0;for(int off=-2;off<=2;++off){auto k=std::clamp<long long>(static_cast<long long>(j)+off,0,static_cast<long long>(raw.size())-1);float g=3-std::abs(off);s+=g*raw[k];w+=g;}ratios[j]=s/w;}
 std::map<int,std::shared_ptr<const std::vector<float>>> sources;for(auto& b:bank)sources.try_emplace(b.id,b.source);
 std::fill(mixed.begin(),mixed.end(),0.f);
 for(auto& ev:out.events){size_t j=std::min(ratios.size()-1,size_t(ev.timeMs+int((ev.endMs-ev.startMs)/(2*ev.speed)))*rate/1000/block);ev.gain=std::min(1.f,ev.gain*ratios[j]);renderEvent(mixed,*sources.at(ev.id),ev);}
 normalizeMix(out,mixed);return out;
}
void normalizeMix(Result& result,const std::vector<float>& mix){
 float peak=0;for(float x:mix)peak=std::max(peak,std::abs(x));
 float gain=.92f/std::max(.92f,peak);
 for(auto& e:result.events)e.gain*=gain;
}
void renderEvent(std::vector<float>& mix,const std::vector<float>& source,const Event& e){
 if(e.speed<=0||e.endMs<=e.startMs)return;
 size_t start=size_t(e.timeMs)*rate/1000;size_t count=size_t(std::lround(double(e.endMs-e.startMs)*rate/(1000*e.speed)));
 size_t fadeIn=size_t(e.fadeIn)*rate/1000,fadeOut=size_t(e.fadeOut)*rate/1000;
 for(size_t i=0;i<count&&start+i<mix.size();++i){float env=1;
  if(fadeIn)env=std::min(env,float(i+1)/fadeIn);if(fadeOut)env=std::min(env,float(count-i)/fadeOut);
  mix[start+i]+=e.gain*env*sample(source,double(e.startMs)*rate/1000+i*e.speed);
 }
}
}
