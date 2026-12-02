#include "matcher.hpp"
#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <limits>
#include <stdexcept>
#include <map>
#include <set>
#include <tuple>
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
    static const auto roots=[](){std::array<std::complex<float>,fftSize/2> out{};for(int k=0;k<fftSize/2;++k)out[k]=std::polar(1.f,-2.f*std::numbers::pi_v<float>*k/fftSize);return out;}();
    for(unsigned n=2;n<=fftSize;n<<=1){for(unsigned i=0;i<fftSize;i+=n){for(unsigned j=0;j<n/2;++j){auto p=x[i+j],q=roots[j*(fftSize/n)]*x[i+j+n/2];x[i+j]=p+q;x[i+j+n/2]=p-q;}}}
    for(int k=1;k<fftSize/2;++k)p[k]=std::norm(x[k])/(float(len)*len);
    return p;
}
struct Texture { std::array<float,2> flatness{},share{}; };
static Texture texture(const Raw& raw){
 Texture t;double total=0;for(float x:raw)total+=x;
 constexpr std::array<double,2> low{300,2000},high{3000,8000};
 for(int b=0;b<2;++b){
  int lo=std::max(1,int(std::ceil(low[b]*fftSize/rate))),hi=std::min(fftSize/2,int(std::ceil(high[b]*fftSize/rate)));
  double sum=0;for(int k=lo;k<hi;++k)sum+=raw[k];
  double mean=sum/(hi-lo);t.share[b]=float(sum/std::max(total,1e-18));
  if(mean<1e-15)continue;
  double logs=0;for(int k=lo;k<hi;++k)logs+=std::log(std::max(double(raw[k]),mean*1e-5));
  t.flatness[b]=float(std::clamp(std::exp(logs/(hi-lo))/mean,0.,1.));
 }
 return t;
}
static float excessTexture(const Texture& source,const Texture& target){
 float loss=0;
 for(int b=0;b<2;++b){
  // A noisy effect is allowed when the original has matching noisy energy (drums, consonants).
  float excess=std::max(0.f,source.flatness[b]-target.flatness[b]-.025f);
  loss+=excess*std::sqrt(source.share[b])*(b==0?1.8f:1.2f);
 }
 return std::clamp(loss,0.f,1.f);
}
// Coarse spectral-envelope (formant-region) descriptors and harmonic-spacing
// evidence. These describe speech-like timbre, not phoneme recognition.
static VocalProfile vocalProfile(const Raw& raw){
 VocalProfile v;
 double total=0,voice=0;for(float x:raw)total+=x;
 constexpr double lo=280.,hi=3800.;
 for(int k=1;k<fftSize/2;++k){
  double hz=double(k)*rate/fftSize;if(hz<lo||hz>hi)continue;
  voice+=raw[k];double pos=17*std::log(hz/lo)/std::log(hi/lo);int i=std::clamp(int(pos),0,17);
  float frac=float(pos-i);v.envelope[i]+=raw[k]*(1-frac);if(i<17)v.envelope[i+1]+=raw[k]*frac;
 }
 v.voiceShare=float(voice/std::max(total,1e-14));
 if(voice<1e-12)return v;
 auto smooth=v.envelope;double sum=0;
 for(int i=0;i<18;++i){double e=.6*v.envelope[i]+.2*v.envelope[std::max(0,i-1)]+.2*v.envelope[std::min(17,i+1)];smooth[i]=float(std::sqrt(e));sum+=e;}
 for(int i=0;i<18;++i)v.envelope[i]=smooth[i]/float(std::sqrt(std::max(sum,1e-14)));
 // Search a comb of resolved partials. Require several harmonic peaks
 // above their inter-harmonic neighborhoods to avoid treating a lone tone as a voice.
 double best=0;
 for(int f=int(std::ceil(80.*fftSize/rate));f<=int(450.*fftSize/rate);++f){
  double peak=0,valley=0;int count=0,supported=0;
  for(int harmonic=2;harmonic<=12;++harmonic){
   int k=f*harmonic;if(k>=int(3800.*fftSize/rate))break;
   if(k<int(280.*fftSize/rate))continue;
   double p=std::max({raw[k-1],raw[k],raw[k+1]});
   double n=.5*(raw[k-f/2]+raw[k+f/2]);double w=1/std::sqrt(double(harmonic));
   peak+=w*p;valley+=w*n;++count;
   if(p>2*n&&p>voice*.003)++supported;
  }
  if(count<3||supported<3)continue;
  double contrast=std::max(0.,(peak-valley)/std::max(peak+valley,1e-14));
  double q=contrast*std::min(1.,peak/std::max(voice*.25,1e-14))*std::min(1.,supported/5.);
  if(q>best){best=q;v.fundamental=float(f*double(rate)/fftSize);}
 }
 v.periodicity=float(best);return v;
}
static double vocalSimilarity(const VocalProfile& a,const VocalProfile& b){
 double env=0;for(int i=0;i<18;++i)env+=a.envelope[i]*b.envelope[i];
 double pitch=1.;
 if(a.periodicity>.25f&&b.periodicity>.25f&&a.fundamental>0&&b.fundamental>0){
  double cents=1200*std::abs(std::log2(a.fundamental/b.fundamental));pitch=std::exp(-cents/280.);
 }
 double periodicity=1-std::abs(a.periodicity-b.periodicity);
 return std::clamp(.72*env+.18*pitch+.10*periodicity,0.,1.);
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
void addAtoms(std::vector<Atom>& bank,int id,const std::vector<float>& a,int frameMs,int overlapMs,const Speeds& speeds,int maxStarts){
 if(a.empty()||frameMs<=0)return;int duration=int(a.size()*1000/rate);int fade=std::clamp(overlapMs,0,frameMs/2);
 // Multiple durations share one decoded source rather than copying the library.
 auto source=(!bank.empty()&&bank.back().id==id)?bank.back().source:std::make_shared<const std::vector<float>>(a);
 maxStarts=std::max(2,maxStarts);
 for(int pi=0;pi<13;++pi){
  float speed=speeds[pi];if(!std::isfinite(speed)||speed<.25f||speed>4.f)continue;
  int sourceMs=std::max(1,int(std::lround(frameMs*speed)));if(duration<sourceMs)continue;
  int hop=std::max(4,frameMs/3);int available=duration-sourceMs;
  int step=std::max(hop,(available+maxStarts-2)/(maxStarts-1));
  for(int start=0;start<=available;start+=step){
   auto pcm=grain(a,start,frameMs,speed,fade);
   auto raw=frames(pcm,0,pcm.size());auto tex=texture(raw[0]);auto spec=transform(raw,0);float norm=dot(spec,spec);auto w=wave(pcm,0,pcm.size());float wn=wdot(w,w);
   if(norm<1e-12f||wn<1e-8f)continue;
   if(bank.size()>=90000)throw std::runtime_error("SFX index exceeds the device memory safety limit. Use a smaller local library.");
   Spectrum magnitude{};for(size_t z=0;z<spec.size();++z)magnitude[z]=std::sqrt(std::max(0.f,spec[z]));float magnitudeNorm=std::sqrt(std::max(dot(magnitude,magnitude),1e-12f));
   bank.push_back({id,start,start+sourceMs,2*pi-12,magnitude,magnitudeNorm,speed,tex.flatness,tex.share,source,frameMs,fade,vocalProfile(raw[0])});
  }
 }
}

void addMusic(std::vector<Atom>& bank,int id,std::vector<float> audio){
 if(id<10000000||audio.size()<size_t(rate*8/10))return;
 auto source=std::make_shared<const std::vector<float>>(std::move(audio));
 Atom a{};a.id=id;a.source=source;a.frameMs=0;a.speed=1.f;a.endMs=int(source->size()*1000/rate);bank.push_back(std::move(a));
}

static BandValues bandPower(const Raw& raw){
 BandValues p{};
 for(int k=1;k<fftSize/2;++k){double hz=double(k)*rate/fftSize;int b=hz<150?0:hz<500?1:hz<2000?2:3;p[b]+=raw[k];}
 return p;
}
Quality compareAudio(const std::vector<float>& original,const std::vector<float>& reconstructed){
 Quality q;if(original.size()!=reconstructed.size()||original.empty())return q;
 double signal=0,error=0,actual=0;for(size_t k=0;k<original.size();++k){double x=original[k],y=reconstructed[k];if(!std::isfinite(x)||!std::isfinite(y))return Quality{};signal+=x*x;actual+=y*y;error+=(x-y)*(x-y);q.targetPeak=std::max(q.targetPeak,std::abs(x));q.actualPeak=std::max(q.actualPeak,std::abs(y));}
 q.targetRms=std::sqrt(signal/original.size());q.actualRms=std::sqrt(actual/original.size());
 q.waveform=std::clamp(1-std::sqrt(error/std::max(signal,1e-12)),0.,1.);
 BandValues err{};double simSum=0,simWeight=0;constexpr size_t window=rate/10;
 for(size_t p=0;p<original.size();p+=window){
  size_t len=std::min(window,original.size()-p);auto rawA=fft(original,p,len),rawB=fft(reconstructed,p,len);
  auto a=bandPower(rawA),b=bandPower(rawB);
  // Fine-resolution magnitude similarity, not a claim about human perception.
  double aa=0,bb=0,ab=0;for(int k=1;k<fftSize/2;++k){double weight=1+std::min(5.,double(k)*rate/fftSize/500.);aa+=rawA[k]*weight;bb+=rawB[k]*weight;ab+=std::sqrt(double(rawA[k])*rawB[k])*weight;}
  if(aa>1e-12){simSum+=std::sqrt(aa)*std::clamp(ab/std::sqrt(std::max(aa*bb,1e-24)),0.,1.);simWeight+=std::sqrt(aa);}
  for(int j=0;j<4;++j){q.target[j]+=a[j];q.actual[j]+=b[j];double d=std::sqrt(a[j])-std::sqrt(b[j]);err[j]+=d*d;}
 }
 double total=0;for(double x:q.target)total+=x;
 q.timbre=simWeight>0?simSum/simWeight:(actual<1e-12?1:0);
 std::array<double,2> flatWeight{};
 for(size_t p=0;p<original.size();p+=rate/20){
  size_t len=std::min(size_t(rate/20),original.size()-p);auto a=fft(original,p,len),b=fft(reconstructed,p,len);
  auto ta=texture(a),tb=texture(b);double energy=0;for(float v:a)energy+=v;
  for(int j=0;j<2;++j){double w=std::sqrt(energy*ta.share[j]);flatWeight[j]+=w;q.targetFlatness[j]+=w*ta.flatness[j];q.actualFlatness[j]+=w*tb.flatness[j];}
 }
 for(int j=0;j<2;++j)if(flatWeight[j]>0){q.targetFlatness[j]/=flatWeight[j];q.actualFlatness[j]/=flatWeight[j];}
 double envErr=0,envEnergy=0;constexpr size_t envStep=rate/50;
 for(size_t p=0;p<original.size();p+=envStep){double a=0,b=0;size_t end=std::min(original.size(),p+envStep);for(size_t k=p;k<end;++k){a+=double(original[k])*original[k];b+=double(reconstructed[k])*reconstructed[k];}double d=std::sqrt(a)-std::sqrt(b);envErr+=d*d;envEnergy+=a;}
 q.envelope=std::clamp(1-std::sqrt(envErr/std::max(envEnergy,1e-12)),0.,1.);
 double multi=0,weightTotal=0;
 for(size_t win:{size_t(rate/40),size_t(rate/20),size_t(rate/10)}){
  for(size_t p=0;p<original.size();p+=win){size_t len=std::min(win,original.size()-p);auto a=fft(original,p,len),b=fft(reconstructed,p,len);double ab=0,aa=0,bb=0;
   for(int k=1;k<fftSize/2;++k){double w=1+std::min(5.,double(k)*rate/fftSize/500.);aa+=a[k]*w;bb+=b[k]*w;ab+=std::sqrt(double(a[k])*b[k])*w;}
   if(aa>1e-12){double w=std::sqrt(aa)*len;multi+=w*std::clamp(ab/std::sqrt(std::max(aa*bb,1e-24)),0.,1.);weightTotal+=w;}
  }
 }
 q.multiscale=weightTotal>0?multi/weightTotal:(actual<1e-12?1:0);
 q.score=q.waveform;
 for(int j=0;j<4;++j){q.bandScore[j]=std::clamp(1-std::sqrt(err[j]/std::max({q.target[j],total*.001,1e-12})),0.,1.);q.score=std::min(q.score,q.bandScore[j]);}
 return q;
}
static BandValues targetShares(const std::vector<float>& target){
 BandValues p{};constexpr size_t window=rate/10;
 for(size_t i=0;i<target.size();i+=window){auto x=bandPower(fft(target,i,std::min(window,target.size()-i)));for(int b=0;b<4;++b)p[b]+=x[b];}
 double total=0;for(double x:p)total+=x;
 for(auto& x:p)x=std::max(.01,x/std::max(total,1e-12));
 return p;
}

using SourceMap=std::map<int,std::shared_ptr<const std::vector<float>>>;
using Quad=std::array<double,4>;
using Samples=std::vector<float>;
// Butterworth filters at the fixed 24 kHz analysis rate: 150, 500, 2000 Hz crossovers.
struct Biquad { double b0,b1,b2,a1,a2; };
static void applyBiquad(Samples& x,Biquad c){
 double z1=0,z2=0;
 for(auto& s:x){double in=s,y=c.b0*in+z1;z1=c.b1*in-c.a1*y+z2;z2=c.b2*in-c.a2*y;s=float(y);}
}
static Biquad butterworth(double hz,bool high){
 double w=2*std::numbers::pi_v<double>*hz/rate,c=std::cos(w),alpha=std::sin(w)/std::sqrt(2.);
 double a0=1+alpha,b0=(high?1+c:1-c)/2;
 return {b0/a0,(high?-2:2)*b0/a0,b0/a0,-2*c/a0,(1-alpha)/a0};
}
static Samples filterBand(Samples x,int band){
 if(band==0)applyBiquad(x,butterworth(150,false));
 if(band==1){applyBiquad(x,butterworth(500,false));applyBiquad(x,butterworth(150,true));}
 if(band==2){applyBiquad(x,butterworth(2000,false));applyBiquad(x,butterworth(500,true));}
 if(band==3)applyBiquad(x,butterworth(2000,true));
 return x;
}
static constexpr std::array<double,9> fineEdges{0,80,150,300,500,1000,2000,4000,12000};
static Samples fineBand(Samples x,int b){
 if(b<7)applyBiquad(x,butterworth(fineEdges[b+1],false));
 if(b>0)applyBiquad(x,butterworth(fineEdges[b],true));
 return x;
}
static Samples eventPCM(Event e,const SourceMap& sources){
 if(e.speed<=0||e.endMs<=e.startMs)return {};
 size_t n=size_t(std::lround(double(e.endMs-e.startMs)*rate/(1000*e.speed)));
 if(n>size_t(rate))return {};
 Samples x(n,0.f);e.timeMs=0;e.gain=1;renderEvent(x,*sources.at(e.id),e);return x;
}
static size_t samplePos(const Event& e){return size_t(std::max(0,e.timeMs))*rate/1000;}
static void polish(Result& result,const Samples& target,const SourceMap& sources,Samples& mixed,double bassPower){
 auto& events=result.events;if(events.empty()||target.empty())return;
 // Refine actual trigger launch times by up to 3 ms, preserving source and fade.
 // Coordinate descent considers the real overlap residual across the entire track.
 Samples residual(target.size());
 for(size_t k=0;k<target.size();++k)residual[k]=target[k]-mixed[k];
 std::vector<int> originalTime;std::vector<float> originalGain;
 originalTime.reserve(events.size());originalGain.reserve(events.size());
 for(auto& e:events){originalTime.push_back(e.timeMs);originalGain.push_back(e.gain);}
 for(int pass=0;pass<4;++pass)for(size_t j=0;j<events.size();++j){
  size_t i=(pass%2)?events.size()-1-j:j;auto& e=events[i];auto pcm=eventPCM(e,sources);size_t n=pcm.size(),p=samplePos(e);
  if(!n||p+n>=target.size())continue;
  double norm=0;for(size_t k=0;k<n;++k){double dx=pcm[k]-(k?pcm[k-1]:0.f);norm+=double(pcm[k])*pcm[k]+.55*dx*dx;residual[p+k]+=e.gain*pcm[k];}
  if(norm<1e-10){for(size_t k=0;k<n;++k)residual[p+k]-=e.gain*pcm[k];continue;}
  double best=-1e30;float gBest=e.gain;int tBest=e.timeMs;
  for(int sh=-3;sh<=3;++sh){int t=originalTime[i]+sh;if(t<0)continue;size_t q=size_t(t)*rate/1000;if(q+n>=target.size())continue;
   double d=0;for(size_t k=0;k<n;++k){double dx=pcm[k]-(k?pcm[k-1]:0.f);double dr=residual[q+k]-(q+k?residual[q+k-1]:0.f);d+=double(pcm[k])*residual[q+k]+.55*dx*dr;}
   double g=std::clamp((d+norm*originalGain[i])/(2*norm),0.,1.);double delta=g-originalGain[i];
   double score=2*g*d-g*g*norm-norm*delta*delta-.012*norm*g*g*sh*sh;
   if(score>best){best=score;gBest=float(g);tBest=t;}
  }
  e.gain=gBest;e.timeMs=tBest;p=samplePos(e);for(size_t k=0;k<n;++k)residual[p+k]-=e.gain*pcm[k];
 }
 // Assign each grain to its most characteristic spectral region, using real PCM.
 std::vector<int> group(events.size(),0);
 const auto shares=targetShares(target);
 for(size_t i=0;i<events.size();++i){auto pcm=eventPCM(events[i],sources);double best=-1;
  for(int b=0;b<4;++b){auto f=filterBand(pcm,b);double e=0;for(float x:f)e+=double(x)*x;e/=shares[b];if(e>best){best=e;group[i]=b;}}
 }
 // Use short, overlapping analysis windows, without allocating four full-song buffers.
 // Fit band energies including phase interference between groups.
 const size_t step=rate/10;const size_t blocks=(target.size()+step-1)/step;
 std::vector<Quad> scales(blocks,Quad{1,1,1,1});std::vector<size_t> order(events.size());
 for(size_t i=0;i<order.size();++i)order[i]=i;
 std::sort(order.begin(),order.end(),[&](size_t a,size_t b){return events[a].timeMs<events[b].timeMs;});
 size_t first=0;
 for(size_t j=0;j<blocks;++j){
  size_t lo=j*step>step?j*step-step:0,hi=std::min(target.size(),(j+2)*step);
  size_t warm=lo>step?lo-step:0,n=hi-warm,off=lo-warm;if(!n)continue;
  std::array<Samples,4> groups;for(auto& x:groups)x.assign(n,0.f);
  while(first<order.size()&&samplePos(events[order[first]])+size_t(rate)<warm)++first;
  for(size_t k=first;k<order.size();++k){size_t i=order[k];auto& e=events[i];size_t p=samplePos(e);if(p>=hi)break;
   size_t dur=size_t(std::lround(double(e.endMs-e.startMs)*rate/(1000*e.speed)));if(p+dur<=warm)continue;
   auto pcm=eventPCM(e,sources);for(size_t q=0;q<pcm.size()&&p+q<hi;++q)if(p+q>=warm)groups[group[i]][p+q-warm]+=e.gain*pcm[q];
  }
  Samples tar(target.begin()+warm,target.begin()+hi);
  std::array<std::array<Quad,4>,8> R{};std::array<double,8> D{};double total=0;
  for(int b=0;b<8;++b){auto ft=fineBand(tar,b);std::array<Samples,4> fg;for(int g=0;g<4;++g)fg[g]=fineBand(groups[g],b);
   for(size_t k=off;k<n;++k){D[b]+=double(ft[k])*ft[k];for(int g=0;g<4;++g)for(int h=0;h<=g;++h)R[b][g][h]+=double(fg[g][k])*fg[h][k];}
   for(int g=0;g<4;++g)for(int h=0;h<g;++h)R[b][h][g]=R[b][g][h];total+=D[b];
  }
  // Modest relative bass compensation for the playback mismatch; not an engine calibration.
  D[0]*=bassPower;D[1]*=bassPower;total=0;for(double x:D)total+=x;
  auto cost=[&](const Quad& q){
   double loss=0;Quad expected{},generated{};
   for(int b=0;b<8;++b){double power=0;for(int g=0;g<4;++g)for(int h=0;h<4;++h)power+=q[g]*R[b][g][h]*q[h];power=std::max(0.,power);double delta=std::sqrt(power)-std::sqrt(D[b]);
    loss+=.40*delta*delta/std::max({D[b],total*.012,1e-8});
    int coarse=b<6?b/2:3;expected[coarse]+=D[b];generated[coarse]+=power;
   }
   for(int g=0;g<4;++g){double d=std::sqrt(generated[g])-std::sqrt(expected[g]);loss+=d*d/std::max({expected[g],total*.015,1e-8});double r=q[g]-1;loss+=.025*r*r;if(j){double s=q[g]-scales[j-1][g];loss+=.02*s*s;}}
   return loss;
  };
  Quad q{1,1,1,1};double best=cost(q);
  for(double delta:{.4,.2,.1,.05,.025})for(int sweep=0;sweep<4;++sweep)for(int g=0;g<4;++g){
   Quad up=q,down=q;up[g]=std::clamp(q[g]+delta,.4,2.4);down[g]=std::clamp(q[g]-delta,.4,2.4);
   double a=cost(up),b=cost(down);if(a<best&&a<=b){q=up;best=a;}else if(b<best){q=down;best=b;}
  }
  scales[j]=q;
 }
 // Gentle temporal smoothing, suppress abrupt changes in local gain.
 auto unsmoothed=scales;
 for(size_t j=0;j<blocks;++j)for(int g=0;g<4;++g)scales[j][g]=.70*unsmoothed[j][g]+.15*unsmoothed[j?j-1:j][g]+.15*unsmoothed[std::min(j+1,blocks-1)][g];
 // Interpolate gain corrections at each event's midpoint; keep native volume <= 1.
 std::fill(mixed.begin(),mixed.end(),0.f);
 for(size_t i=0;i<events.size();++i){auto& e=events[i];double at=(samplePos(e)+.5*double(e.endMs-e.startMs)*rate/(1000*e.speed))/step-.5;
  at=std::clamp(at,0.,double(blocks-1));size_t lo=size_t(at),hi=std::min(lo+1,blocks-1);double f=at-lo;
  double gain=scales[lo][group[i]]*(1-f)+scales[hi][group[i]]*f;e.gain=float(std::min(1.,e.gain*gain));renderEvent(mixed,*sources.at(e.id),e);
 }
 std::stable_sort(events.begin(),events.end(),[](auto& a,auto& b){return a.timeMs<b.timeMs;});
 double energy=0,error=0;for(size_t k=0;k<target.size();++k){energy+=double(target[k])*target[k];double d=target[k]-mixed[k];error+=d*d;}
 result.fit=energy>0?std::clamp(1-error/energy,0.,1.):1.;
}



static int jitterOffset(size_t index,int variant){
 if(!variant)return 0;
 // Deterministic independent offsets, two ranges of launch jitter.
 unsigned x=unsigned(index+1)*2654435761u+unsigned(variant)*2246822519u;
 x^=x>>16;x*=2246822519u;x^=x>>13;
 int radius=variant==1?1:3;
 return int(x%unsigned(2*radius+1))-radius;
}
static void renderVariant(const Result& result,const SourceMap& sources,Samples& mix,int variant){
 std::fill(mix.begin(),mix.end(),0.f);
 for(size_t i=0;i<result.events.size();++i){auto e=result.events[i];e.timeMs=std::max(0,e.timeMs+jitterOffset(i,variant));renderEvent(mix,*sources.at(e.id),e);}
}
static void protectPeaks(Result& result,const Samples& target,const SourceMap& sources,Samples& mix,float headroom){
 if(target.empty()||result.events.empty())return;
 float targetPeak=0;for(float x:target)targetPeak=std::max(targetPeak,std::abs(x));
 const float ceiling=std::clamp(std::min(headroom,targetPeak*1.12f),.00001f,.96f);
 const float stressCeiling=std::min(.96f,ceiling*1.12f);
 constexpr size_t step=rate/100;
 std::vector<float> gains((mix.size()+step-1)/step,1.f);
 Samples stress(mix.size());
 for(int pass=0;pass<3;++pass){
  std::fill(gains.begin(),gains.end(),1.f);
  for(int variant=0;variant<=3;++variant){
   if(variant)renderVariant(result,sources,stress,variant);
   auto& pcm=variant?stress:mix;float limit=variant?stressCeiling:ceiling;
   for(size_t p=0;p<pcm.size();++p){float v=std::abs(pcm[p]);if(v>limit)gains[p/step]=std::min(gains[p/step],limit/v);}
  }
  bool limited=false;
  for(auto& ev:result.events){
   size_t start=samplePos(ev),end=std::min(mix.size(),start+size_t(std::lround(double(ev.endMs-ev.startMs)*rate/(1000*ev.speed)))+size_t(rate*3/1000));
   if(start>=end)continue;
   size_t first=start>size_t(rate*3/1000)?(start-rate*3/1000)/step:0;
   float g=1.f;for(size_t j=first;j<=(end-1)/step;++j)g=std::min(g,gains[j]);
   if(g<.999f){ev.gain*=g;limited=true;}
  }
  if(!limited)break;
  renderVariant(result,sources,mix,0);
 }
 float peak=0,stressPeak=0;
 for(float x:mix)peak=std::max(peak,std::abs(x));
 for(int v=1;v<=3;++v){renderVariant(result,sources,stress,v);for(float x:stress)stressPeak=std::max(stressPeak,std::abs(x));}
 float gain=std::min({1.f,ceiling/std::max(ceiling,peak),stressCeiling/std::max(stressCeiling,stressPeak)});
 for(auto& e:result.events)e.gain*=gain;
 for(auto& x:mix)x*=gain;
 result.stressPeak=stressPeak*gain;
}

// Compare final candidate mixes with the original's texture, spectrum and dynamics.
// All candidates adjust gains of the same selected native events: no extra reconstruction.
static double textureLoss(const Samples& target,const Samples& mix,double bassPower){
 double total=0,weightTotal=0;
 constexpr size_t step=rate/20;
 for(size_t p=0;p<target.size();p+=step){
  size_t n=std::min(step,target.size()-p);auto a=fft(target,p,n),b=fft(mix,p,n);
  auto pa=bandPower(a),pb=bandPower(b);auto ta=texture(a),tb=texture(b);
  double aa=0,bb=0,ab=0,energy=0,generated=0;
  for(int k=1;k<fftSize/2;++k){double w=1+std::min(4.,double(k)*rate/fftSize/500.);aa+=a[k]*w;bb+=b[k]*w;ab+=std::sqrt(double(a[k])*b[k])*w;energy+=a[k];generated+=b[k];}
  if(energy<1e-12)continue;
  double loss=.8*(1-std::clamp(ab/std::sqrt(std::max(aa*bb,1e-24)),0.,1.));
  for(int j=0;j<2;++j){
   double d=tb.flatness[j]-ta.flatness[j];
   loss+=(d>0?2.2:.45)*d*d*std::sqrt(ta.share[j]);
  }
  pa[0]*=bassPower;
  for(int j=0;j<4;++j){double d=std::sqrt(pa[j])-std::sqrt(pb[j]);loss+=.09*d*d/std::max({pa[j],energy*.015,1e-12});}
  double loud=std::sqrt(generated/std::max(energy,1e-12))-1;
  loss+=.55*loud*loud;
  double w=std::sqrt(energy);total+=w*loss;weightTotal+=w;
 }
 return total/std::max(weightTotal,1e-12);
}
// Fit loudness with the real rendered mix, not individual SFX amplitude sums.
// Accept only improvements to the joint texture/dynamics objective after peak protection.
static void finishVolume(Result& result,const Samples& target,const SourceMap& sources,Samples& mix,double bassPower,float headroom){
 if(result.events.empty()||mix.empty())return;
 double targetEnergy=0;for(float x:target)targetEnergy+=double(x)*x;
 if(targetEnergy<1e-12)return;
 constexpr size_t step=rate/20;
 std::vector<float> ratios((mix.size()+step-1)/step,1.f);
 double bestLoss=textureLoss(target,mix,bassPower);
 std::vector<float> base,best;
 for(auto& ev:result.events)base.push_back(ev.gain);best=base;
 double bestStress=result.stressPeak;
 double energy=0;for(float x:mix)energy+=double(x)*x;
 double global=std::sqrt(targetEnergy/std::max(energy,1e-12));
 for(size_t j=0;j<ratios.size();++j){
  size_t lo=j*step,hi=std::min(mix.size(),(j+1)*step);double a=0,b=0;
  for(size_t p=lo;p<hi;++p){a+=double(target[p])*target[p];b+=double(mix[p])*mix[p];}
  ratios[j]=std::clamp(float(std::sqrt((a+1e-8)/(b+1e-8))),.65f,1.55f);
 }
 auto smooth=ratios;for(size_t j=0;j<ratios.size();++j)smooth[j]=.5f*ratios[j]+.25f*ratios[j?j-1:j]+.25f*ratios[std::min(j+1,ratios.size()-1)];
 Samples trial(mix.size());
 for(float strength:{.35f,.7f,1.f}){
  for(size_t j=0;j<result.events.size();++j){auto& e=result.events[j];
   double pos=(samplePos(e)+.5*double(e.endMs-e.startMs)*rate/(1000*e.speed))/step-.5;
   pos=std::clamp(pos,0.,double(smooth.size()-1));size_t lo=size_t(pos),hi=std::min(lo+1,smooth.size()-1);double frac=pos-lo;
   double local=smooth[lo]*(1-frac)+smooth[hi]*frac;
   double correction=.7*local+.3*std::clamp(global,.65,1.55);
   // Do not recover loudness by increasing rough grains disproportionately.
   double g=1+strength*(correction-1)*(correction>1?std::clamp(1.-double(e.roughness),.25,1.):1.);
   e.gain=float(std::clamp(base[j]*g,0.,1.));
  }
  renderVariant(result,sources,trial,0);
  protectPeaks(result,target,sources,trial,headroom);
  double loss=textureLoss(target,trial,bassPower);
  if(loss<bestLoss){bestLoss=loss;bestStress=result.stressPeak;for(size_t j=0;j<best.size();++j)best[j]=result.events[j].gain;}
 }
 for(size_t j=0;j<best.size();++j)result.events[j].gain=best[j];
 result.stressPeak=bestStress;renderVariant(result,sources,mix,0);
}
static void refineTexture(Result& result,const Samples& target,const SourceMap& sources,Samples& mix,double bassPower){
 if(result.events.empty()||mix.empty())return;
 // Retain original gains and accept the best bounded correction by measured loss.
 std::vector<float> base,best;base.reserve(result.events.size());
 for(auto& e:result.events)base.push_back(e.gain);best=base;
 double bestLoss=textureLoss(target,mix,bassPower);
 double baseEnergy=0,targetEnergy=0;for(size_t p=0;p<mix.size();++p){baseEnergy+=double(mix[p])*mix[p];targetEnergy+=double(target[p])*target[p];}
 Samples trial(mix.size());double chosen=0;
 for(float strength:{.25f,.50f,.75f}){
  for(size_t j=0;j<result.events.size();++j){auto& e=result.events[j];float pitch=.015f*std::max(0,std::abs(e.pitch)-4);e.gain=base[j]*std::clamp(1-strength*(e.roughness+pitch),.35f,1.f);}
  renderVariant(result,sources,trial,0);
  // Restore volume primarily with relatively clean grains, never amplify noisy grains again.
  constexpr size_t step=rate/10;std::vector<float> restore((mix.size()+step-1)/step,1.f);
  for(size_t j=0;j<restore.size();++j){double a=0,b=0;for(size_t p=j*step;p<std::min(mix.size(),(j+1)*step);++p){a+=double(mix[p])*mix[p];b+=double(trial[p])*trial[p];}restore[j]=std::clamp(float(std::sqrt((a+1e-8)/(b+1e-8))),1.f,1.30f);}
  for(auto& e:result.events){double mid=(samplePos(e)+.5*double(e.endMs-e.startMs)*rate/(1000*e.speed))/step;size_t j=std::min(restore.size()-1,size_t(mid));float g=1+(restore[j]-1)*std::clamp(1-2*e.roughness,0.f,1.f);e.gain=std::min(1.f,e.gain*g);}
  renderVariant(result,sources,trial,0);
  double energy=0;for(float x:trial)energy+=double(x)*x;
  if(energy<.70*baseEnergy||energy<.55*targetEnergy)continue;
  double loss=textureLoss(target,trial,bassPower);
  if(loss<bestLoss){bestLoss=loss;chosen=strength;for(size_t j=0;j<result.events.size();++j)best[j]=result.events[j].gain;}
 }
 for(size_t j=0;j<result.events.size();++j)result.events[j].gain=best[j];
 result.textureCorrection=chosen;
 renderVariant(result,sources,mix,0);
}

// Tonal/percussive separation via spectral persistence and temporal energy.
// This is a soft component mask, not a neural vocal stem separator.
struct ComponentProfile{Raw tonal{},transient{};double tonalEnergy=0,transientEnergy=0;};
static ComponentProfile componentProfile(const Frames& f){
 ComponentProfile c;
 for(int k=1;k<fftSize/2-1;++k){
  double steady=std::min(f[1][k],f[2][k]);
  double nearby=(f[0][k-1]+f[0][k+1])*.5;
  double prominence=std::clamp(double(f[0][k])/std::max(nearby,1e-14),.0,4.);
  double persist=std::clamp(2*steady/std::max(double(f[1][k]+f[2][k]),1e-14),0.,1.);
  double mask=std::clamp(.15+.65*persist+.12*(prominence-1),.05,.95);
  c.tonal[k]=float(f[0][k]*mask);c.transient[k]=f[0][k]-c.tonal[k];
  c.tonalEnergy+=c.tonal[k];c.transientEnergy+=c.transient[k];
 }
 return c;
}
static double voiceSimilarity(const Raw& a,const Raw& b){
 double aa=0,bb=0,ab=0;
 int lo=int(std::ceil(300.*fftSize/rate)),hi=int(3500.*fftSize/rate);
 for(int k=lo;k<hi;++k){aa+=a[k];bb+=b[k];ab+=std::sqrt(double(a[k])*b[k]);}
 return aa<1e-12?(bb<1e-12?1.:0.):std::clamp(ab/std::sqrt(std::max(aa*bb,1e-24)),0.,1.);
}
static double componentLoss(const ComponentProfile& a,const ComponentProfile& b){
 double loss=0,total=a.tonalEnergy+a.transientEnergy;
 for(int k=1;k<fftSize/2-1;++k){
  double hz=double(k)*rate/fftSize;
  double w=hz>=300&&hz<3500?2.:hz>=3500?.8:.45;
  double dt=std::sqrt(a.tonal[k])-std::sqrt(b.tonal[k]);
  double dp=std::sqrt(a.transient[k])-std::sqrt(b.transient[k]);
  loss+=w*(.75*dt*dt+.25*dp*dp);
 }
 return loss/std::max(total,1e-10);
}
static double localMixLoss(const Raw& wanted,const Texture& wantedTexture,const Samples& generated,size_t len,const Samples* original=nullptr,size_t offset=0,const ComponentProfile* components=nullptr){
 auto actual=fft(generated,0,len);auto actualTexture=texture(actual);
 double aa=0,bb=0,ab=0,energy=0,actualEnergy=0,err=0;
 for(int k=1;k<fftSize/2;++k){
  double hz=double(k)*rate/fftSize;
  double w=1+std::min(5.,hz/450.);
  double x=std::sqrt(double(wanted[k])),y=std::sqrt(double(actual[k]));
  aa+=w*x*x;bb+=w*y*y;ab+=w*x*y;err+=w*(x-y)*(x-y);energy+=wanted[k];actualEnergy+=actual[k];
 }
 if(energy<1e-15)return actualEnergy;
 double loss=.55*err/std::max(aa,1e-12)+.45*(1-std::clamp(ab/std::sqrt(std::max(aa*bb,1e-24)),0.,1.));
 for(int b=0;b<2;++b){double d=actualTexture.flatness[b]-wantedTexture.flatness[b];loss+=(d>0?2.8:.35)*d*d*std::sqrt(wantedTexture.share[b]);}
 double rms=std::sqrt(actualEnergy/energy)-1;
 double phaseError=0,phaseEnergy=0;
 if(original){constexpr size_t block=rate/1000;for(size_t i=0;i<len;i+=block){
  double a=0,b=0;size_t end=std::min(len,i+block);for(size_t j=i;j<end;++j){a+=(*original)[offset+j];b+=generated[j];}
  phaseError+=(a-b)*(a-b);phaseEnergy+=a*a;
 }}
 if(components){
  auto generatedComponents=componentProfile(frames(generated,0,len));
  loss+=.18*componentLoss(*components,generatedComponents)+.16*(1-voiceSimilarity(wanted,actual));
 }
 return loss+.6*rms*rms+(original?.15*phaseError/std::max(phaseEnergy,1e-8):0.);
}
// Inspect the actual source dynamics before deciding how much audio to cover.
// Short windows retain percussive changes; long windows avoid restarting tonal effects.
static int chooseFrame(const Samples& audio,size_t p,int fallback,bool shortAvailable,bool longAvailable){
 if(!longAvailable)return fallback;
 constexpr size_t step=rate/50;std::array<double,8> rms{},diff{};
 for(size_t j=0;j<rms.size();++j){size_t lo=p+j*step,hi=std::min(audio.size(),lo+step);if(lo>=hi)continue;
  double e=0,d=0;for(size_t k=lo;k<hi;++k){double x=audio[k];e+=x*x;if(k>0){double v=x-audio[k-1];d+=v*v;}}
  rms[j]=std::sqrt(e/(hi-lo));diff[j]=std::sqrt(d/(hi-lo));
 }
 double maxR=*std::max_element(rms.begin(),rms.end()),maxD=*std::max_element(diff.begin(),diff.end());
 bool transient=false;
 if(maxR>1e-5)for(size_t j=1;j<rms.size();++j){
  if(rms[j]>.30*maxR&&rms[j]>1.65*rms[j-1]+.04*maxR)transient=true;
  if(maxD>1e-5&&diff[j]>.30*maxD&&diff[j]>1.75*diff[j-1]+.05*maxD)transient=true;
 }
 if(transient)return shortAvailable?72:fallback;
 return 160;
}
// Leave-one-out evaluation of each native effect against the actual mix, over its
// entire audible interval. Preserve sounds which make a measurable contribution.
static void pruneRandom(Result& result,const Samples& target,const SourceMap& sources,Samples& mix){
 if(result.events.empty())return;
 std::vector<size_t> order(result.events.size());for(size_t i=0;i<order.size();++i)order[i]=i;
 std::sort(order.begin(),order.end(),[&](size_t a,size_t b){return result.events[a].roughness>result.events[b].roughness;});
 for(size_t index:order){auto& e=result.events[index];if(e.gain<=0||e.id>=10000000)continue;
  auto pcm=eventPCM(e,sources);size_t start=samplePos(e);if(pcm.empty()||start>=mix.size())continue;
  size_t end=std::min(mix.size(),start+pcm.size());
  double before=0,after=0,weight=0;
  constexpr size_t step=rate/20;
  for(size_t p=start;p<end;p+=step){size_t n=std::min(step,end-p);
   auto wanted=fft(target,p,n);auto tex=texture(wanted);
   Samples test(mix.begin()+p,mix.begin()+p+n);double energy=0;for(size_t k=0;k<n;++k)energy+=double(target[p+k])*target[p+k];
   double w=std::sqrt(energy+1e-8);
   before+=w*localMixLoss(wanted,tex,test,n,&target,p);
   for(size_t k=0;k<n;++k)test[k]-=e.gain*pcm[p-start+k];
   after+=w*localMixLoss(wanted,tex,test,n,&target,p);weight+=w;
  }
  if(weight>0&&(after-before)/weight < -(e.roughness>.20f?.0002:.002)){
   for(size_t p=start;p<end;++p)mix[p]-=e.gain*pcm[p-start];e.gain=0;++result.removedEvents;
  }
 }
 result.events.erase(std::remove_if(result.events.begin(),result.events.end(),[](auto& e){return e.gain<=0;}),result.events.end());
 renderVariant(result,sources,mix,0);
}
Result match(const std::vector<float>& a,const std::vector<Atom>& bank,int defaultFrameMs,int layers,int budget,int defaultOverlapMs,float headroom,float continuity,const Tuning& tuning){
 Result out;if(defaultFrameMs<=0||bank.empty()||a.empty())return out;
 bool longAvailable=tuning.adaptiveFrames&&std::any_of(bank.begin(),bank.end(),[](auto& x){return x.frameMs==160;});
 bool shortAvailable=tuning.adaptiveFrames&&std::any_of(bank.begin(),bank.end(),[](auto& x){return x.frameMs==72;});
 bool adaptive=longAvailable;
 defaultOverlapMs=std::clamp(defaultOverlapMs,0,defaultFrameMs/2);
 // In the long-grain mode use a wider step to reduce unnecessary restarts and simultaneous voices.
 const std::array<int,11> jitter{0,3,-4,2,-1,5,-3,1,-2,4,-5};
 // Maintain the actual low-rate overlap residual rather than fitting each frame in isolation.
 std::vector<float> mixed(a.size(),0.f);
 double total=0,error=0;struct Previous{size_t atom;int start;};std::vector<Previous> previous;size_t previousPos=0;
 size_t p=0,frameIndex=0;
 for(;p<a.size();){
  int frameMs=chooseFrame(a,p,defaultFrameMs,shortAvailable,longAvailable);
  int overlapMs=frameMs==160&&adaptive?48:frameMs==72&&adaptive?24:defaultOverlapMs;
  size_t n=size_t(rate)*frameMs/1000;
  size_t baseHop=adaptive?size_t(rate)*(frameMs==160?64:frameMs==72?28:40)/1000:std::max<size_t>(1,(n-size_t(rate)*overlapMs/1000)/2);
  const size_t hop=std::max<size_t>(rate/100,int(baseHop)+jitter[frameIndex++%jitter.size()]*rate/1000);
  struct Advance { size_t& p;size_t hop;~Advance(){p+=hop;} } advance{p,hop};
  size_t len=std::min(n,a.size()-p);std::vector<float> remain(n,0.f);for(size_t k=0;k<len;++k)remain[k]=a[p+k]-mixed[p+k];auto sr=spectrum(remain,0,n);auto originalFrames=frames(a,p,len);auto originalSpec=transform(originalFrames,0);auto targetTexture=texture(originalFrames[0]);auto components=componentProfile(originalFrames);emphasize(remain);auto wr=wave(remain,0,n);
  float initial=dot(sr,sr),winit=wdot(wr,wr);
  total+=winit;if(initial<1e-12f||winit<1e-7f){previous.clear();continue;}
  // Shortlist plausible timbres once, then optimize actual wave correlation and spectrum jointly.
  using Pair=std::pair<float,size_t>;std::vector<Pair> shortlist;shortlist.reserve(bank.size());
  Spectrum residualMagnitude{};for(size_t z=0;z<sr.size();++z)residualMagnitude[z]=std::sqrt(std::max(0.f,sr[z]));
  for(size_t i=0;i<bank.size();++i){auto& b=bank[i];if(!b.frameMs||(adaptive&&b.frameMs!=frameMs))continue;float q=dot(residualMagnitude,b.magnitude)/b.magnitudeNorm;
   if(tuning.cleanTexture){float rough=excessTexture(Texture{b.flatness,b.textureShare},targetTexture);q/=1+1.6f*rough+.012f*std::max(0,std::abs(b.pitch)-4);}
   if(q>0)shortlist.emplace_back(q,i);}
  size_t keep=std::min<size_t>(80,shortlist.size());
  if(keep<shortlist.size())std::nth_element(shortlist.begin(),shortlist.begin()+keep,shortlist.end(),[](auto& x,auto& y){return x.first>y.first;});
  shortlist.resize(keep);
  for(auto& prev:previous)if((!adaptive||bank[prev.atom].frameMs==frameMs)&&std::none_of(shortlist.begin(),shortlist.end(),[&](auto& x){return x.second==prev.atom;}))shortlist.emplace_back(0.f,prev.atom);
  // Give quiet but audible frequency regions their own candidate quota.
  auto binFor=[](float hz){return std::clamp(int((bands-1)*std::log1p((hz*fftSize/rate)/3.f)/std::log1p((fftSize/2-1)/3.f)),0,bands-1);};
  std::array<int,5> edges{0,binFor(150),binFor(500),binFor(2000),bands};
  Spectrum weights{},targetMag{},spectralResidual{},spillMask{};
  float totalMag=0;for(size_t z=0;z<sr.size();++z)totalMag+=std::max(0.f,sr[z]);
  for(int band=0;band<4;++band){
   float energy=0;for(int s=0;s<slices;++s)for(int k=edges[band];k<edges[band+1];++k)energy+=sr[s*bands+k];
   const auto& priority=tuning.priority;
   float weight=priority[band]/std::sqrt(std::max({energy,totalMag*.018f,1e-12f}));
   for(int s=0;s<slices;++s)for(int k=edges[band];k<edges[band+1];++k){auto z=s*bands+k;// Give resolved harmonic peaks a modest bonus without suppressing broadband transients.
    float local=(originalSpec[s*bands+std::max(0,k-2)]+originalSpec[s*bands+std::max(0,k-1)]+originalSpec[z]+originalSpec[s*bands+std::min(bands-1,k+1)]+originalSpec[s*bands+std::min(bands-1,k+2)])*.2f;
    float prominence=std::clamp(originalSpec[z]/std::max(local,1e-12f),1.f,3.f);
    float presence=std::clamp(std::sqrt(originalSpec[z]/std::max(sr[z],1e-12f)),.55f,1.f);
    weights[z]=weight*(1+.16f*(prominence-1))*presence;targetMag[z]=residualMagnitude[z]*weights[z];
    // Penalize energy outside the original spectral support rather than chasing artifacts in the residual.
    float localMean=energy/std::max(1,slices*(edges[band+1]-edges[band]));
    spillMask[z]=std::clamp(1-originalSpec[z]/std::max(localMean*.35f,1e-12f),0.f,1.f);
   }
   if(energy<totalMag*.002f)continue;
   std::vector<Pair> region;region.reserve(bank.size());
   for(size_t i=0;i<bank.size();++i){auto& x=bank[i];if(!x.frameMs||(adaptive&&x.frameMs!=frameMs))continue;float d=0,norm=0;
    for(int s=0;s<slices;++s)for(int k=edges[band];k<edges[band+1];++k){auto z=s*bands+k;d+=residualMagnitude[z]*x.magnitude[z];norm+=x.magnitude[z]*x.magnitude[z];}
    if(d>0&&norm>1e-14f){float q=d/std::sqrt(norm+.12f*x.magnitudeNorm*x.magnitudeNorm);
     if(tuning.cleanTexture)q/=1+1.4f*excessTexture(Texture{x.flatness,x.textureShare},targetTexture)+.012f*std::max(0,std::abs(x.pitch)-4);
     region.emplace_back(q,i);}
   }
   size_t keepRegion=std::min<size_t>(36,region.size());if(keepRegion<region.size())std::nth_element(region.begin(),region.begin()+keepRegion,region.end(),[](auto& x,auto& y){return x.first>y.first;});
   for(size_t j=0;j<keepRegion;++j)if(std::none_of(shortlist.begin(),shortlist.end(),[&](auto& x){return x.second==region[j].second;}))shortlist.push_back(region[j]);
  }
  spectralResidual=targetMag;
  float specEnergy=std::max(dot(targetMag,targetMag),1e-8f);
  std::vector<size_t> chosen;std::vector<float> gains;std::vector<int> starts;
  struct Candidate{size_t index;int start;std::vector<float> pcm;float norm;Spectrum mag;float magNorm;float roughness;float regularizer;float mismatch;};std::vector<Candidate> candidates;
  for(auto [unused,i]:shortlist){auto& b=bank[i];int duration=int(b.source->size()*1000/rate);int bestStart=b.startMs;float best=-1;std::vector<float> bestPcm;
   auto evaluateStart=[&](int start,float continuityBonus){
    if(start<0||start+b.endMs-b.startMs>duration)return;
    auto pcm=grain(*b.source,start,frameMs,b.speed,overlapMs);emphasize(pcm);float d=0,norm=0;for(size_t k=0;k<len;k+=2){d+=remain[k]*pcm[k];norm+=pcm[k]*pcm[k];}
    float score=d>0?d*d/std::max(norm,1e-8f):0;score*=continuityBonus;
    if(score>best){best=score;bestStart=start;bestPcm=std::move(pcm);}
   };
   for(int shift=-(adaptive?5:3);shift<=(adaptive?5:3);++shift)evaluateStart(b.startMs+shift,1.f);
   for(auto& prev:previous){auto& old=bank[prev.atom];if(old.id!=b.id||old.pitch!=b.pitch)continue;
    int expected=prev.start+int(std::lround(double(p-previousPos)*1000/rate*b.speed));
    for(int shift=-2;shift<=2;++shift)evaluateStart(expected+shift,1.08f);
   }
   if(bestPcm.empty())continue;
   // Recompute the actual shifted and faded PCM spectrum, before pre-emphasis.
   Spectrum exactMagnitude=b.magnitude;Texture candidateTexture{b.flatness,b.textureShare};if(bestStart!=b.startMs){auto raw=frames(grain(*b.source,bestStart,frameMs,b.speed,overlapMs),0,n);auto exact=transform(raw,0);candidateTexture=texture(raw[0]);for(size_t z=0;z<exact.size();++z)exactMagnitude[z]=std::sqrt(std::max(0.f,exact[z]));}
   if(std::any_of(candidates.begin(),candidates.end(),[&](const Candidate& c){auto& old=bank[c.index];return old.id==b.id&&old.pitch==b.pitch&&c.start==bestStart;}))continue;
   float norm=0;for(size_t k=0;k<len;++k)norm+=bestPcm[k]*bestPcm[k];if(norm>1e-7f){
    Spectrum mag{};float spill=0;
    for(size_t z=0;z<mag.size();++z){mag[z]=exactMagnitude[z]*weights[z];spill+=mag[z]*mag[z]*spillMask[z];}
    float mn=dot(mag,mag),rough=excessTexture(candidateTexture,targetTexture),regularizer=0;
    // Compare all three temporal slices to the original, not only the energy residual.
    float fullDot=0,fullA=0,fullB=0;
    for(size_t z=0;z<mag.size();++z){float want=std::sqrt(std::max(originalSpec[z],0.f))*weights[z];fullDot+=want*mag[z];fullA+=want*want;fullB+=mag[z]*mag[z];}
    float sim=fullDot/std::sqrt(std::max(fullA*fullB,1e-12f));
    float off=std::clamp(spill/std::max(mn,1e-12f),0.f,1.f);
    float mismatch=std::clamp(1-sim+.65f*off,0.f,1.f);
    if(tuning.componentFit){
     // Reject narrow metallic peaks that have no support in the original voice band.
     auto raw=fft(grain(*b.source,bestStart,frameMs,b.speed,overlapMs),0,n);
     double unsupported=0,power=0;
     int lo=int(300.*fftSize/rate),hi=int(3500.*fftSize/rate);
     for(int k=lo;k<hi;++k){double e=raw[k];power+=e;
      double ref=std::max({originalFrames[0][k-1],originalFrames[0][k],originalFrames[0][k+1]});
      if(e>raw[k-1]&&e>raw[k+1]&&ref<.015*std::max(double(originalFrames[0][lo]),1e-10))unsupported+=e;
     }
     if(power>1e-10&&unsupported/power>.38)continue;
     // Keep the original hard random-effect gates below.
    }
    if(tuning.rejectRandom&&(rough>.52f||off>.60f||sim<.22f))continue;
    if(tuning.cleanTexture)regularizer=mn*(1.0f*rough+.008f*std::max(0,std::abs(b.pitch)-4))+ .35f*spill;
    if(tuning.rejectRandom)regularizer+=mn*.60f*mismatch*mismatch;
    if(tuning.componentFit)regularizer+=mn*.008f*std::max(0,std::abs(b.pitch)-4);
    candidates.push_back({i,bestStart,std::move(bestPcm),norm,mag,mn,rough,regularizer,mismatch});}
  }
  float frameEnergy=0;for(size_t k=0;k<len;++k)frameEnergy+=remain[k]*remain[k];
  const float waveWeight=float(tuning.waveformWeight)/std::max(frameEnergy,1e-8f),specWeight=float(1-tuning.waveformWeight)/specEnergy;
  std::vector<size_t> used;
  Samples actualFrame(n,0.f),trialFrame(n,0.f);for(size_t k=0;k<len;++k)actualFrame[k]=mixed[p+k];
  int layerLimit=layers;
  if(tuning.cleanTexture){
   // More layers only for genuinely noisy/complex transients; keep tonal passages sparse.
   float noise=std::max(targetTexture.flatness[0],targetTexture.flatness[1]);
   layerLimit=std::min(layers,adaptive?(frameMs==160?5:6):(noise>.30f?7:6));
   if(tuning.componentFit&&components.tonalEnergy>components.transientEnergy)layerLimit=std::min(layers,layerLimit+1);
  }
  for(int j=0;j<layerLimit;++j){
   size_t best=candidates.size();float bestGain=0,bestScore=0;
   struct Ranked{size_t index;float gain,score;};std::vector<Ranked> ranked;
   for(size_t ci=0;ci<candidates.size();++ci){
    if(std::find(used.begin(),used.end(),ci)!=used.end())continue;auto& c=candidates[ci];auto& b=bank[c.index];
    float d=0;for(size_t k=0;k<len;++k)d+=remain[k]*c.pcm[k];
    float combined=waveWeight*d+specWeight*dot(spectralResidual,c.mag);float norm=waveWeight*c.norm+specWeight*(c.magNorm+c.regularizer);if(combined<=0||norm<=0)continue;float g=std::clamp(combined/norm,0.f,1.f);float q=2*g*combined-g*g*norm;
    for(auto& prev:previous){auto& old=bank[prev.atom];if(old.id!=b.id||old.pitch!=b.pitch)continue;int expected=prev.start+int(std::lround(double(p-previousPos)*1000/rate*b.speed));int delta=std::abs(c.start-expected);if(delta<=6){q*=1+continuity*(1.f-delta/7.f);break;}}
    if(tuning.trueMix&&q>0)ranked.push_back({ci,g,q});
    if(q>bestScore){bestScore=q;bestGain=g;best=ci;}
   }
   
   if(tuning.trueMix&&!ranked.empty()){
    size_t count=std::min<size_t>(tuning.componentFit?8:6,ranked.size());
    std::partial_sort(ranked.begin(),ranked.begin()+count,ranked.end(),[](auto& x,auto& y){return x.score>y.score;});
    double before=localMixLoss(originalFrames[0],targetTexture,actualFrame,len,adaptive?&a:nullptr,p,tuning.componentFit?&components:nullptr);
    double bestLoss=before;
    size_t selected=candidates.size();float selectedGain=0;
    for(size_t ri=0;ri<count;++ri){auto r=ranked[ri];auto& c=candidates[r.index];auto& b=bank[c.index];
     auto raw=grain(*b.source,c.start,frameMs,b.speed,overlapMs);
     for(float multiplier:{.50f,.80f,1.f,1.25f,1.50f}){
      float g=std::clamp(r.gain*multiplier,0.f,1.f);if(g<.012f)continue;
      trialFrame=actualFrame;for(size_t k=0;k<len;++k)trialFrame[k]+=g*raw[k];
      double loss=localMixLoss(originalFrames[0],targetTexture,trialFrame,len,adaptive?&a:nullptr,p,tuning.componentFit?&components:nullptr)+.008*c.roughness*g*g;
      if(tuning.rejectRandom)loss+=.07*c.mismatch*c.mismatch*g*g+.015*c.roughness*g;
      // Do not add a fragment that worsens the measured current mix.
      if(loss<bestLoss){bestLoss=loss;selected=r.index;selectedGain=g;}
     }
    }
    if(selected==candidates.size()||before-bestLoss<(tuning.rejectRandom?.0012:.00015))break;
    best=selected;bestGain=selectedGain;bestScore=std::max(bestScore,.0011f);
   }
   if(best==candidates.size()||bestScore<(tuning.cleanTexture?.0010f:.0004f)||bestGain<.012f)break;
   auto& c=candidates[best];used.push_back(best);chosen.push_back(c.index);gains.push_back(bestGain);starts.push_back(c.start);
   for(size_t k=0;k<len;++k)remain[k]-=bestGain*c.pcm[k];for(size_t z=0;z<spectralResidual.size();++z)spectralResidual[z]-=bestGain*c.mag[z];
   if(tuning.trueMix){auto& b=bank[c.index];auto raw=grain(*b.source,c.start,frameMs,b.speed,overlapMs);for(size_t k=0;k<len;++k)actualFrame[k]+=bestGain*raw[k];}
   for(int pass=0;pass<(tuning.trueMix?0:2);++pass)for(size_t u=0;u<used.size();++u){
    auto& x=candidates[used[u]];float d=0;for(size_t k=0;k<len;++k)d+=remain[k]*x.pcm[k];
    float combined=waveWeight*d+specWeight*dot(spectralResidual,x.mag);float norm=waveWeight*x.norm+specWeight*(x.magNorm+x.regularizer);float old=gains[u],next=std::clamp(old+(combined-specWeight*x.regularizer*old)/std::max(norm,1e-8f),0.f,1.f);gains[u]=next;
    for(size_t k=0;k<len;++k)remain[k]-=(next-old)*x.pcm[k];for(size_t z=0;z<spectralResidual.size();++z)spectralResidual[z]-=(next-old)*x.mag[z];
   }
  }
  for(size_t j=0;j<chosen.size();++j){
   if(gains[j]<.012f)continue;if(budget>0&&int(out.events.size())>=budget){out.capped=true;return out;}
   auto& b=bank[chosen[j]];int dur=std::min(frameMs,int(len*1000/rate));if(dur<1)continue;
   int sourceDuration=int(b.source->size()*1000/rate);int end=std::min(sourceDuration,starts[j]+std::max(1,int(std::lround(dur*b.speed))));
   int fade=std::min(overlapMs,dur/2);float g=gains[j];
   out.events.push_back({b.id,int(p*1000/rate),starts[j],end,int(j),b.pitch,fade,fade,g,b.speed,sourceDuration,candidates[used[j]].roughness});
   renderEvent(mixed,*b.source,out.events.back());
  }
  previous.clear();for(size_t j=0;j<chosen.size();++j)if(gains[j]>=.012f)previous.push_back({chosen[j],starts[j]});previousPos=p;error+=wdot(wave(remain,0,n),wave(remain,0,n));
 }
 double e=0,d=0;for(size_t k=0;k<a.size();++k){e+=double(a[k])*a[k];double delta=a[k]-mixed[k];d+=delta*delta;}out.fit=e>0?std::clamp(1-d/e,0.,1.):1.;// Match the slow loudness envelope rather than leaving regular grain-level volume holes.
 const size_t block=rate/80;std::vector<float> ratios((a.size()+block-1)/block,1.f);
 for(size_t j=0;j<ratios.size();++j){size_t lo=j*block,hi=std::min(a.size(),lo+block);double x=0,y=0;for(size_t k=lo;k<hi;++k){x+=double(a[k])*a[k];y+=double(mixed[k])*mixed[k];}ratios[j]=std::clamp(float(std::sqrt((x+1e-6)/(y+1e-6))),.60f,1.55f);}
 auto raw=ratios;for(size_t j=0;j<ratios.size();++j){float s=0,w=0;for(int off=-2;off<=2;++off){auto k=std::clamp<long long>(static_cast<long long>(j)+off,0,static_cast<long long>(raw.size())-1);float g=3-std::abs(off);s+=g*raw[k];w+=g;}ratios[j]=s/w;}
 std::map<int,std::shared_ptr<const std::vector<float>>> sources;for(auto& b:bank)sources.try_emplace(b.id,b.source);
 std::fill(mixed.begin(),mixed.end(),0.f);
 for(auto& ev:out.events){size_t j=std::min(ratios.size()-1,size_t(ev.timeMs+int((ev.endMs-ev.startMs)/(2*ev.speed)))*rate/1000/block);ev.gain=std::min(1.f,ev.gain*ratios[j]);renderEvent(mixed,*sources.at(ev.id),ev);}
 
 if(tuning.trueMix){
  auto initialEvents=out.events;double initialLoss=textureLoss(a,mixed,tuning.bassPower);
  polish(out,a,sources,mixed,tuning.bassPower);
  if(textureLoss(a,mixed,tuning.bassPower)>initialLoss){out.events=std::move(initialEvents);renderVariant(out,sources,mixed,0);}
 }else polish(out,a,sources,mixed,tuning.bassPower);
 if(tuning.cleanTexture)refineTexture(out,a,sources,mixed,tuning.bassPower);
 if(tuning.rejectRandom)pruneRandom(out,a,sources,mixed);
 // Drop effectively inaudible events before the final timing stress check.
 if(tuning.cleanTexture){out.events.erase(std::remove_if(out.events.begin(),out.events.end(),[](auto& ev){return ev.gain<.006f;}),out.events.end());renderVariant(out,sources,mixed,0);}
 protectPeaks(out,a,sources,mixed,headroom);
 if(tuning.trueMix)finishVolume(out,a,sources,mixed,tuning.bassPower,headroom);
 return out;
}

// Music-library matching is deliberately conservative. A song is not a noise atom:
// it can only contribute a >=2 s passage with matching temporal spectrum and phase.
// One song channel is used and only non-overlapping intervals are emitted.
using MusicFeature=std::array<float,32>;
static MusicFeature musicFeature(const Samples& x,size_t p){
 auto r=fft(x,p,std::min<size_t>(rate/10,x.size()-p));MusicFeature f{};double norm=0;
 for(int k=1;k<fftSize/2;++k){int b=std::clamp(int(31*std::log1p(double(k)/3)/std::log1p(double(fftSize/2-1)/3)),0,31);f[b]+=r[k];}
 for(float& v:f){v=std::sqrt(v);norm+=double(v)*v;}
 if(norm>1e-13)for(float& v:f)v/=std::sqrt(norm);
 return f;
}
static float musicSim(const MusicFeature& a,const MusicFeature& b){float d=0;for(size_t k=0;k<a.size();++k)d+=a[k]*b[k];return d;}
struct SongChoice { Event event{};double score=0; };
static std::vector<Event> selectMusic(const Samples& target,const std::vector<Atom>& bank,int durationMs=2000,const std::vector<Event>& occupied={}){
 constexpr size_t step=rate/10;const size_t block=size_t(rate)*durationMs/1000,framesPerBlock=block/step;
 size_t blocks=target.size()/block;if(!blocks)return {};
 std::vector<MusicFeature> goal;for(size_t p=0;p<target.size();p+=step)goal.push_back(musicFeature(target,p));
 std::vector<SongChoice> best(blocks);
 for(auto& atom:bank){if(atom.frameMs||atom.id<10000000||!atom.source)continue;auto& src=*atom.source;
  if(src.size()<block)continue;
  std::vector<MusicFeature> feats;for(size_t p=0;p<src.size();p+=step)feats.push_back(musicFeature(src,p));
  for(size_t j=0;j<blocks;++j){
   size_t t=j*block,fi=j*framesPerBlock;
   if(std::any_of(occupied.begin(),occupied.end(),[&](const Event& e){size_t begin=samplePos(e),end=begin+size_t(e.endMs-e.startMs)*rate/1000;return t<end&&t+block>begin;}))continue;
   std::vector<std::pair<float,size_t>> top;
   for(size_t q=0;q+block<=src.size();q+=step){
    size_t si=q/step;float score=0;for(size_t z:{size_t(0),framesPerBlock/4,framesPerBlock/2,3*framesPerBlock/4})score+=musicSim(goal[fi+z],feats[si+z]);
    if(score<3.65f)continue;
    if(top.size()<5){top.emplace_back(score,q);std::sort(top.begin(),top.end(),std::greater<>());}
    else if(score>top.back().first){top.back()={score,q};std::sort(top.begin(),top.end(),std::greater<>());}
   }
   for(auto [coarse,q]:top){
    // Refine source offset against low-frequency waveform, using 1 ms means
    // rather than brittle single-sample correlations.
    double bestCorr=0;size_t aligned=q;double gain=0;
    size_t lo=q>step?q-step:0,hi=std::min(src.size()-block,q+step);
    for(size_t off=lo;off<=hi;off+=rate/1000){
     double aa=0,bb=0,ab=0;
     for(size_t k=0;k<block;k+=rate/100){double a=0,b=0;for(size_t z=0;z<size_t(rate/1000);++z){a+=target[t+k+z];b+=src[off+k+z];}
      aa+=a*a;bb+=b*b;ab+=a*b;
     }
     double corr=ab/std::sqrt(std::max(aa*bb,1e-18));
     if(corr>bestCorr&&bb>1e-9){bestCorr=corr;aligned=off;gain=ab/bb;}
    }
    if(bestCorr<(durationMs<1000?.82:.72)||gain<.04||gain>1.10)continue;
    // Verify every 100 ms slice at the refined offset, including quiet passages.
    double avg=0,minSim=1;for(size_t z=0;z<framesPerBlock;++z){auto f=musicFeature(src,aligned+z*step);double s=musicSim(goal[fi+z],f);avg+=s;minSim=std::min(minSim,s);}
    avg/=framesPerBlock;if(avg<(durationMs<1000?.965:.955)||minSim<.78)continue;
    int start=int(std::lround(double(aligned)*1000/rate));
    if(size_t(start+durationMs)*rate/1000>src.size())continue;
    Event e{atom.id,int(t*1000/rate),start,start+durationMs,0,0,20,20,float(std::min(1.,gain)),1.f,int(src.size()*1000/rate),0};
    // Verify that the actual native integer-millisecond crop improves waveform
    // and envelope, not merely its averaged spectral fingerprint.
    Samples actual(block);auto local=e;local.timeMs=0;renderEvent(actual,src,local);
    double signal=0,error=0;for(size_t k=0;k<block;++k){double a=target[t+k],d=a-actual[k];signal+=a*a;error+=d*d;}
    double reduction=1-error/std::max(signal,1e-12);if(reduction<(durationMs<1000?.48:.35))continue;
    double score=.60*reduction+.40*avg;
    if(score>best[j].score)best[j]={e,score};
   }
  }
 }
 // Limit to eight different official songs and merge continuous crops from the
 // same track to avoid avoidable song loads and restarts.
 std::vector<Event> out;std::set<int> ids;
 for(auto& c:best){if(c.score<=0)continue;auto e=c.event;if(!ids.contains(e.id)&&ids.size()>=8)continue;ids.insert(e.id);
  if(!out.empty()){auto& old=out.back();if(old.id==e.id&&old.timeMs+old.endMs-old.startMs==e.timeMs&&std::abs(old.endMs-e.startMs)<=1&&std::abs(old.gain-e.gain)<.06f){old.endMs=e.endMs;continue;}}
  out.push_back(e);
 }
 return out;
}
// Compare whole-track metrics on the same input and simulated native mixer.
// The alternate is never accepted just because its added objective is smaller.
bool addMusicIfMatching(std::vector<Atom>& bank,int id,std::vector<float> audio,const Samples& target,size_t memoryLimit,bool& memorySkipped){
 memorySkipped=false;std::vector<Atom> temp;addMusic(temp,id,std::move(audio));if(temp.empty())return false;
 auto found=selectMusic(target,temp,2000);if(found.empty())found=selectMusic(target,temp,800);
 if(found.empty())return false;
 size_t bytes=temp[0].source->size()*sizeof(float);for(auto& x:bank)if(!x.frameMs)bytes+=x.source->size()*sizeof(float);
 if(bytes>memoryLimit){memorySkipped=true;return false;}
 bank.push_back(std::move(temp[0]));return true;
}
struct GuardMetrics{double voice=0,voiceLevel=0,rough=0,volume=0,timbre=0,envelope=0;};
static GuardMetrics guardMetrics(const Samples& target,const Samples& mix){
 GuardMetrics g;auto q=compareAudio(target,mix);g.timbre=q.timbre;g.envelope=q.envelope;
 g.rough=std::max(0.,q.actualFlatness[0]-q.targetFlatness[0])+std::max(0.,q.actualFlatness[1]-q.targetFlatness[1]);
 g.volume=std::abs(20*std::log10(std::max(q.actualRms,1e-12)/std::max(q.targetRms,1e-12)));
 double ta=0,tb=0,weight=0;
 for(size_t p=0;p<target.size();p+=rate/10){size_t n=std::min(size_t(rate/10),target.size()-p);auto a=fft(target,p,n),b=fft(mix,p,n);
  double aa=0,bb=0;for(int k=int(300.*fftSize/rate);k<int(3500.*fftSize/rate);++k){aa+=a[k];bb+=b[k];}
  double w=std::sqrt(aa);g.voice+=w*voiceSimilarity(a,b);weight+=w;ta+=aa;tb+=bb;
 }
 g.voice/=std::max(weight,1e-12);
 g.voiceLevel=std::abs(10*std::log10(std::max(tb,1e-12)/std::max(ta,1e-12)));
 return g;
}
static bool acceptAlternate(const GuardMetrics& base,const GuardMetrics& next){
 return next.voice>=base.voice+.001&&next.voiceLevel<=base.voiceLevel+.05&&next.rough<=base.rough+.001
  &&next.volume<=base.volume+.03&&next.timbre>=base.timbre&&next.envelope>=base.envelope-.002;
}
// Bounded speech-like index, grouped by source, pitch and native duration.
// Only existing native events are substituted. All changes are measured against
// the actual overlapping PCM, with the original v0.1.21 anti-random loss as a gate.
struct ReplacementStats{int tried=0,accepted=0,indexed=0,voiced=0,consonant=0,additions=0,retained=0,reverted=0;};
static ReplacementStats refineVocalEvents(Result& r,const Samples& target,const std::vector<Atom>& bank,const SourceMap& sources,Samples& mix){
 ReplacementStats stats;
 std::map<std::tuple<int,int,int>,const Atom*> representatives;
 for(auto& a:bank){
  if(!a.frameMs||a.vocal.voiceShare<.10f)continue;
  auto key=std::make_tuple(a.id,a.pitch,a.frameMs);auto it=representatives.find(key);
  auto quality=[](const Atom& x){return x.vocal.voiceShare*(.5f+.5f*x.vocal.periodicity)/(1+.5f*x.flatness[0]);};
  if(it==representatives.end()||quality(a)>quality(*it->second))representatives[key]=&a;
 }
 std::map<int,std::vector<const Atom*>> index;
 for(auto& [key,a]:representatives)index[a->frameMs].push_back(a);
 for(auto& [duration,list]:index){
  std::stable_sort(list.begin(),list.end(),[](auto a,auto b){return a->vocal.voiceShare*(.5+a->vocal.periodicity)>b->vocal.voiceShare*(.5+b->vocal.periodicity);});
  if(list.size()>1800)list.resize(1800);stats.indexed+=int(list.size());
 }
 for(int pass=0;pass<2;++pass){
  for(size_t j=0;j<r.events.size();++j){
   size_t i=pass?r.events.size()-1-j:j;auto old=r.events[i];
   if(old.id>=10000000||old.gain<.012f)continue;
   auto previous=eventPCM(old,sources);size_t start=samplePos(old),n=previous.size();
   if(n<rate/25||start+n>mix.size())continue;
   int duration=int(std::lround(1000.*n/rate));int frame=duration<84?72:duration<128?96:160;
   auto it=index.find(frame);if(it==index.end())continue;
   auto wanted=frames(target,start,n);auto tex=texture(wanted[0]);auto profile=vocalProfile(wanted[0]);
   if(profile.voiceShare<.10f)continue;
   Samples actual(mix.begin()+start,mix.begin()+start+n),without=actual;
   for(size_t k=0;k<n;++k)without[k]-=old.gain*previous[k];
   auto original=transform(wanted,0);Spectrum mag{};for(size_t z=0;z<mag.size();++z)mag[z]=std::sqrt(std::max(0.f,original[z]));
   float norm=std::sqrt(std::max(dot(mag,mag),1e-12f));
   // Evaluate source crops with compatible timbre and harmonic spacing first.
   std::vector<std::pair<double,const Atom*>> best;
   for(auto a:it->second){
    if(std::abs(a->pitch)>8&&profile.periodicity>.3f)continue;
    double spectral=dot(mag,a->magnitude)/std::max(norm*a->magnitudeNorm,1e-12f);
    double rough=excessTexture(Texture{a->flatness,a->textureShare},tex);
    if(spectral<.30||rough>.30)continue;
    double score=.60*vocalSimilarity(profile,a->vocal)+.40*spectral-.22*rough;
    if(best.size()<5||score>best.back().first){
     best.emplace_back(score,a);std::stable_sort(best.begin(),best.end(),[](auto& x,auto& y){return x.first>y.first;});if(best.size()>5)best.pop_back();
    }
   }
   auto voiceCost=[&](const Raw& raw){auto vp=vocalProfile(raw);double energyA=0,energyB=0;
    for(int k=int(300.*fftSize/rate);k<int(3500.*fftSize/rate);++k){energyA+=wanted[0][k];energyB+=raw[k];}
    double level=std::sqrt(energyB/std::max(energyA,1e-12))-1;
    return .55*(1-voiceSimilarity(wanted[0],raw))+.30*(1-vocalSimilarity(profile,vp))+.15*level*level;
   };
   auto oldRaw=fft(actual,0,n);auto oldTex=texture(oldRaw);
   double oldLoss=localMixLoss(wanted[0],tex,actual,n,&target,start),oldVoice=voiceCost(oldRaw);
   double bestCost=oldLoss+.45*oldVoice;Event selected=old;Samples chosen;
   auto consider=[&](Event e){
    auto pcm=eventPCM(e,sources);if(pcm.size()!=n&&std::abs(int(pcm.size())-int(n))>rate/1000)return;
    pcm.resize(n,0.f);double ab=0,bb=0;
    for(size_t k=0;k<n;++k){
     double a=target[start+k]-without[k],b=pcm[k];double da=a-(k?target[start+k-1]-without[k-1]:0.),db=b-(k?pcm[k-1]:0.);
     ab+=a*b+.7*da*db;bb+=b*b+.7*db*db;
    }
    if(bb<1e-10)return;
    double optimal=std::clamp(ab/bb,0.,1.);
    for(double gain:{optimal,std::clamp(double(old.gain)*.8,0.,1.),std::clamp(double(old.gain),0.,1.),std::clamp(double(old.gain)*1.15,0.,1.)}){
     if(gain<.012)continue;Samples trial=without;for(size_t k=0;k<n;++k)trial[k]+=float(gain)*pcm[k];
     auto raw=fft(trial,0,n);auto trialTex=texture(raw);
     if(trialTex.flatness[0]>std::max(oldTex.flatness[0],tex.flatness[0])+.003f)continue;
     double loss=localMixLoss(wanted[0],tex,trial,n,&target,start);double voice=voiceCost(raw);++stats.tried;
     double cost=loss+.45*voice;
     if(loss>oldLoss+.0005||voice>oldVoice-.0005||cost>=bestCost-.0003)continue;
     e.gain=float(gain);selected=e;chosen=std::move(trial);bestCost=cost;
    }
   };
   // First allow improvements in the original event's source crop and gain.
   for(int shift:{0,-2,2,-4,4}){auto e=old;e.startMs+=shift;e.endMs+=shift;if(e.startMs>=0&&e.endMs<=e.sourceDuration)consider(e);}
   for(auto [score,a]:best){
    for(int shift:{0,-2,2}){
     Event e=old;e.id=a->id;e.pitch=a->pitch;e.speed=a->speed;e.startMs=a->startMs+shift;
     e.sourceDuration=int(a->source->size()*1000/rate);e.endMs=e.startMs+int(std::lround(duration*e.speed));
     e.roughness=excessTexture(Texture{a->flatness,a->textureShare},tex);
     if(e.startMs>=0&&e.endMs<=e.sourceDuration)consider(e);
    }
   }
   if(!chosen.empty()){r.events[i]=selected;std::copy(chosen.begin(),chosen.end(),mix.begin()+start);++stats.accepted;}
  }
  // Re-render between passes to remove rounding/truncation drift.
  renderVariant(r,sources,mix,0);
 }
 // Search missing voice-band energy with separate voiced and unvoiced
// profiles. These are speech-like cues, not isolated words or vocal stems.
 return stats;
}
static double speechCost(const Raw& wanted,const Raw& actual,const VocalProfile& profile){
 auto vp=vocalProfile(actual);
 double aa=0,bb=0,err=0,off=0;
 int lo=int(300.*fftSize/rate),hi=int(6500.*fftSize/rate);
 for(int k=lo;k<hi;++k){
  double w=k<int(3500.*fftSize/rate)?1.:.40;
  double a=std::sqrt(double(wanted[k])),b=std::sqrt(double(actual[k]));
  aa+=w*a*a;bb+=w*b*b;err+=w*(a-b)*(a-b);
  double support=std::max({wanted[k-1],wanted[k],wanted[k+1]});
  double excess=std::max(0.,b-1.6*std::sqrt(support));off+=w*excess*excess;
 }
 return .45*err/std::max(aa,1e-12)+.25*(1-voiceSimilarity(wanted,actual))
       +.20*(1-vocalSimilarity(profile,vp))+.10*off/std::max(aa+bb,1e-12);
}
static void recoverSpeechGaps(Result& r,const Samples& target,const std::vector<Atom>& bank,const SourceMap& sources,Samples& mix,ReplacementStats& stats){
 std::vector<const Atom*> voiced,unvoiced;
 // Keep distinct native source crops instead of selecting only one crop per effect.
 for(auto& a:bank){
  if(a.frameMs!=72||a.vocal.voiceShare<.16f||std::abs(a.pitch)>8)continue;
  if(a.vocal.periodicity>=.25f)voiced.push_back(&a);else if(a.vocal.periodicity<=.18f)unvoiced.push_back(&a);
 }
 if(voiced.empty()&&unvoiced.empty())return;
 constexpr size_t n=rate*72/1000,hop=rate*100/1000;
 for(size_t p=0;p+n<=target.size();p+=hop){
  auto wanted=frames(target,p,n);auto tex=texture(wanted[0]);auto profile=vocalProfile(wanted[0]);
  if(profile.voiceShare<.18f)continue;
  Samples actual(mix.begin()+p,mix.begin()+p+n);auto oldRaw=fft(actual,0,n);auto oldTex=texture(oldRaw);
  bool tonal=profile.periodicity>=.25f;
  bool transient=!tonal&&profile.voiceShare>.30f&&tex.flatness[0]>.12f;
  if(!tonal&&!transient)continue;
  if(tonal)++stats.voiced;else ++stats.consonant;
  auto& candidates=tonal?voiced:unvoiced;if(candidates.empty())continue;
  double aa=0,bb=0;
  for(int k=int(300.*fftSize/rate);k<int(6500.*fftSize/rate);++k){aa+=wanted[0][k];bb+=oldRaw[k];}
  if(aa<1e-8||bb>aa*1.35)continue;
  auto spec=transform(wanted,0);Spectrum missing{},full{};
  auto present=transform(frames(actual,0,n),0);
  for(size_t z=0;z<spec.size();++z){full[z]=std::sqrt(std::max(0.f,spec[z]));missing[z]=std::max(0.f,full[z]-std::sqrt(std::max(0.f,present[z])));}
  double fn=std::sqrt(std::max(dot(full,full),1e-12f)),mn=std::sqrt(std::max(dot(missing,missing),1e-12f));
  std::vector<std::pair<double,const Atom*>> top;
  for(auto a:candidates){
   double sim=dot(full,a->magnitude)/std::max(fn*a->magnitudeNorm,1e-12);
   double rough=excessTexture(Texture{a->flatness,a->textureShare},tex);
   if(sim<.40||rough>.25)continue;
   if(tonal&&profile.fundamental>0&&a->vocal.fundamental>0&&std::abs(std::log2(profile.fundamental/a->vocal.fundamental))>.20)continue;
   double fit=dot(missing,a->magnitude)/std::max(mn*a->magnitudeNorm,1e-12);
   double score=.40*fit+.35*vocalSimilarity(profile,a->vocal)+.25*sim-.30*rough;
   if(top.size()<6||score>top.back().first){top.emplace_back(score,a);std::stable_sort(top.begin(),top.end(),[](auto& x,auto& y){return x.first>y.first;});if(top.size()>6)top.pop_back();}
  }
  double baseLoss=localMixLoss(wanted[0],tex,actual,n,&target,p),baseVoice=speechCost(wanted[0],oldRaw,profile);
  double best=baseLoss+.65*baseVoice;Event selected{};Samples chosen;
  for(auto [score,a]:top){
   auto pcm=grain(*a->source,a->startMs,72,a->speed,24);
   double ab=0,power=0;for(size_t k=0;k<n;++k){double x=target[p+k]-actual[k],y=pcm[k];double dx=x-(k?target[p+k-1]-actual[k-1]:0.),dy=y-(k?pcm[k-1]:0.);ab+=x*y+.8*dx*dy;power+=y*y+.8*dy*dy;}
   if(power<1e-10)continue;
   double gain=std::clamp(ab/power,0.,.55);
   for(double g:{gain*.65,gain,std::min(.55,gain*1.3)}){
    if(g<.012)continue;Samples trial=actual;for(size_t k=0;k<n;++k)trial[k]+=float(g)*pcm[k];
    auto raw=fft(trial,0,n);auto newTex=texture(raw);
    if(newTex.flatness[0]>std::max(oldTex.flatness[0],tex.flatness[0])+.003f)continue;
    double loss=localMixLoss(wanted[0],tex,trial,n,&target,p),voice=speechCost(wanted[0],raw,profile);++stats.tried;
    double cost=loss+.65*voice;
    if(loss>baseLoss-.0005||voice>baseVoice-.002||cost>=best-.001)continue;
    selected={a->id,int(p*1000/rate),a->startMs,a->endMs,0,a->pitch,24,24,float(g),a->speed,int(a->source->size()*1000/rate),excessTexture(Texture{a->flatness,a->textureShare},tex)};
    best=cost;chosen=std::move(trial);
   }
  }
  if(!chosen.empty()){
   r.events.push_back(selected);std::copy(chosen.begin(),chosen.end(),mix.begin()+p);++stats.additions;
  }
 }
 renderVariant(r,sources,mix,0);
}
// Decide at section level, including the boundary padding of overlapping SFX.
// Replacement events retain the original index until this step. Additions are
// appended. No global rerender candidate is substituted wholesale.
static void retainLocalSections(Result& base,const Result& edited,const Samples& target,const SourceMap& sources,Samples& mix,ReplacementStats& stats){
 const size_t count=base.events.size(),section=rate*2,padding=rate/4;
 std::vector<std::vector<size_t>> changes((target.size()+section-1)/section);
 auto different=[](const Event& a,const Event& b){return a.id!=b.id||a.startMs!=b.startMs||a.endMs!=b.endMs||a.pitch!=b.pitch||std::abs(a.gain-b.gain)>1e-6f;};
 for(size_t i=0;i<edited.events.size();++i){
  if(i<count&&!different(base.events[i],edited.events[i]))continue;
  auto p=samplePos(edited.events[i]);if(p>=target.size())continue;changes[p/section].push_back(i);
 }
 int kept=0,added=0;
 for(size_t s=0;s<changes.size();++s){
  auto& items=changes[s];if(items.empty())continue;
  size_t start=s*section>padding?s*section-padding:0,end=std::min(target.size(),(s+1)*section+padding);
  Samples want(target.begin()+start,target.begin()+end),old(mix.begin()+start,mix.begin()+end),trial=old;
  auto apply=[&](Event e,float sign){
   size_t p=samplePos(e);if(p<start)return;auto pcm=eventPCM(e,sources);
   for(size_t k=0;k<pcm.size()&&p-start+k<trial.size();++k)trial[p-start+k]+=sign*e.gain*pcm[k];
  };
  for(auto i:items){if(i<count)apply(base.events[i],-1);apply(edited.events[i],1);}
  auto before=guardMetrics(want,old),after=guardMetrics(want,trial);
  // Accept an audible-region proxy improvement and bounded tradeoffs, not a
  // mandatory improvement of every whole-track number.
  bool ok=after.voice>=before.voice+.0005&&after.voiceLevel<=before.voiceLevel+.35
   &&after.rough<=before.rough+.008&&after.timbre>=before.timbre-.008
   &&after.envelope>=before.envelope-.012&&after.volume<=before.volume+.30;
  if(!ok){++stats.reverted;continue;}
  for(auto i:items){if(i<count){base.events[i]=edited.events[i];++kept;}else{base.events.push_back(edited.events[i]);++added;}}
  std::copy(trial.begin(),trial.end(),mix.begin()+start);++stats.retained;
 }
 stats.accepted=kept;stats.additions=added;renderVariant(base,sources,mix,0);
}
// AI separation is performed outside the game. Both isolated stems are used
// as analysis targets only; every emitted object refers to native game audio.
Result matchStems(const Samples& vocals,const Samples& backing,const std::vector<Atom>& bank,int frameMs,int overlapMs){
 Result result;if(vocals.empty()||vocals.size()!=backing.size()||bank.empty())return result;
 Samples target(vocals.size());for(size_t i=0;i<target.size();++i)target[i]=vocals[i]+backing[i];
 SourceMap sources;for(auto& b:bank)sources.try_emplace(b.id,b.source);
 std::vector<Atom> instrumental,voice;
 for(auto& a:bank){
  if(a.frameMs!=40)instrumental.push_back(a);
  if(a.frameMs==40&&a.vocal.voiceShare>=.12f)voice.push_back(a);
 }
 // If no short vocal-like crops exist, use existing 72 ms atoms rather than
 // quietly reverting to mixture matching.
 int voiceFrame=40,voiceFade=12;
 if(voice.empty()){voiceFrame=72;voiceFade=24;for(auto& a:bank)if(a.frameMs==72)voice.push_back(a);}
 Tuning inst;auto share=targetShares(backing);for(int i=0;i<4;++i)inst.priority[i]=std::clamp(std::sqrt(share[i]/.25),.65,1.65);
 inst.waveformWeight=.48;inst.cleanTexture=true;inst.trueMix=true;inst.adaptiveFrames=true;inst.rejectRandom=true;
 inst.bassPower=1.;
 auto songs=selectMusic(backing,instrumental,2000);auto shortSongs=selectMusic(backing,instrumental,800,songs);
 songs.insert(songs.end(),shortSongs.begin(),shortSongs.end());
 Samples residual=backing;Samples nativeMusic(target.size());for(auto& e:songs)renderEvent(nativeMusic,*sources.at(e.id),e);
 for(size_t i=0;i<residual.size();++i)residual[i]-=nativeMusic[i];
 auto b=match(residual,instrumental,frameMs,7,0,overlapMs,.96f,.36f,inst);
 b.events.insert(b.events.end(),songs.begin(),songs.end());
 // Analyze speech-like regions independently, with 14 ms hops for 40 ms
 // grains. This does not claim phoneme recognition or speech synthesis.
 Tuning vt;vt.priority={.55,1.25,1.55,1.15};vt.waveformWeight=.43;
 vt.cleanTexture=true;vt.trueMix=true;vt.rejectRandom=true;vt.componentFit=true;vt.bassPower=1.;
 auto v=match(vocals,voice,voiceFrame,4,0,voiceFade,.96f,.30f,vt);
 result.events=std::move(b.events);int instrumentCount=int(result.events.size());
 for(auto e:v.events){e.lane+=10;result.events.push_back(e);}
 result.removedEvents=b.removedEvents+v.removedEvents;
 std::stable_sort(result.events.begin(),result.events.end(),[](auto& a,auto& b){return a.timeMs<b.timeMs;});
 Samples mixed(target.size());renderVariant(result,sources,mixed,0);protectPeaks(result,target,sources,mixed,.96f);
 Samples voiceMix(target.size());for(auto& e:result.events)if(e.lane>=10)renderEvent(voiceMix,*sources.at(e.id),e);
 auto qv=compareAudio(vocals,voiceMix);result.quality=compareAudio(target,mixed);
 auto& q=result.quality;q.stemMode=true;q.instrumentTriggers=instrumentCount;q.vocalTriggers=int(v.events.size());
 q.isolatedVoiceSimilarity=qv.timbre;q.isolatedVoiceEnvelope=qv.envelope;
 q.isolatedVoiceLevelDb=20*std::log10(std::max(qv.actualRms,1e-12)/std::max(qv.targetRms,1e-12));
 q.voiceBandSimilarity=guardMetrics(target,mixed).voice;q.stressPeak=result.stressPeak;
 q.removedEvents=result.removedEvents;q.songEvents=int(songs.size());q.vocalAtoms=int(voice.size());
 for(auto& a:bank)if(!a.frameMs)++q.songsScanned;
 std::vector<std::pair<size_t,int>> boundaries;double voiceTime=0;
 for(auto& e:result.events){size_t p=samplePos(e),end=std::min(target.size(),p+size_t(std::lround(double(e.endMs-e.startMs)*rate/(1000*e.speed))));if(p>=end)continue;boundaries.emplace_back(p,1);boundaries.emplace_back(end,-1);voiceTime+=end-p;
  double duration=double(e.endMs-e.startMs)/e.speed;q.meanDurationMs+=duration;if(duration>=140)++q.longEvents;if(duration<=80)++q.shortEvents;}
 std::sort(boundaries.begin(),boundaries.end());int active=0;for(auto [pos,delta]:boundaries){active+=delta;q.peakVoices=std::max(q.peakVoices,active);}
 q.averageVoices=voiceTime/target.size();if(!result.events.empty())q.meanDurationMs/=result.events.size();
 q.rmsErrorDb=20*std::log10(std::max(q.actualRms,1e-12)/std::max(q.targetRms,1e-12));
 result.fit=q.score;result.attempts=1;result.accepted=!result.events.empty();return result;
}
Result autoMatch(const std::vector<float>& audio,const std::vector<Atom>& bank,int frameMs,int overlapMs,const std::function<void(int,const Quality&)>& progress){
 Result result;if(audio.empty()||bank.empty())return result;
 SourceMap sources;for(auto& b:bank)sources.try_emplace(b.id,b.source);
 Tuning tuning;auto shares=targetShares(audio);
 for(int i=0;i<4;++i)tuning.priority[i]=std::clamp(std::sqrt(shares[i]/.25),.65,1.65);
 tuning.waveformWeight=.48;
 tuning.cleanTexture=true;tuning.trueMix=true;tuning.adaptiveFrames=true;tuning.rejectRandom=true;
 tuning.bassPower=1.+.18*std::clamp(shares[0]/.45,0.,1.); // adapt the experimentally derived correction to the track
 // Reconstruct exactly once, retaining the per-track calibration and internal polishing.
 auto songs=selectMusic(audio,bank,2000);
 auto shorter=selectMusic(audio,bank,800,songs);songs.insert(songs.end(),shorter.begin(),shorter.end());
 std::stable_sort(songs.begin(),songs.end(),[](auto& a,auto& b){return a.timeMs<b.timeMs;});
 Samples musicMix(audio.size(),0.f),residual=audio;
 for(auto& e:songs)renderEvent(musicMix,*sources.at(e.id),e);
 for(size_t i=0;i<residual.size();++i)residual[i]-=musicMix[i];
 result=match(residual,bank,frameMs,7,0,overlapMs,.96f,.36f,tuning);
 result.events.insert(result.events.end(),songs.begin(),songs.end());
 std::stable_sort(result.events.begin(),result.events.end(),[](auto& a,auto& b){return a.timeMs<b.timeMs;});
 Samples rendered(audio.size(),0.f);
 renderVariant(result,sources,rendered,0);
 if(!songs.empty())protectPeaks(result,audio,sources,rendered,.96f);
 auto baseline=guardMetrics(audio,rendered);bool alternateSelected=false;auto selected=baseline;
 // First optimize existing events and then fill verified speech-like gaps.
 ReplacementStats stats;double trialVoice=baseline.voice,trialTimbre=baseline.timbre,trialEnvelope=baseline.envelope,trialRough=baseline.rough;
 if(std::any_of(bank.begin(),bank.end(),[](auto& a){return a.frameMs>0;})){
  auto candidate=result;Samples trial=rendered;
  stats=refineVocalEvents(candidate,audio,bank,sources,trial);
  recoverSpeechGaps(candidate,audio,bank,sources,trial,stats);
  auto metrics=guardMetrics(audio,trial);trialVoice=metrics.voice;trialTimbre=metrics.timbre;trialEnvelope=metrics.envelope;trialRough=metrics.rough;
  auto local=result;Samples localMix=rendered;
  retainLocalSections(local,candidate,audio,sources,localMix,stats);
  if(stats.retained){
   protectPeaks(local,audio,sources,localMix,.96f);
   auto finalMetrics=guardMetrics(audio,localMix);
   // Preserve the local gains unless cumulative degradation is material.
   if(finalMetrics.voice>=baseline.voice&&finalMetrics.timbre>=baseline.timbre-.012&&finalMetrics.rough<=baseline.rough+.012&&finalMetrics.envelope>=baseline.envelope-.02&&finalMetrics.volume<=baseline.volume+.45&&finalMetrics.voiceLevel<=baseline.voiceLevel+.45){
    result=std::move(local);rendered=std::move(localMix);selected=finalMetrics;alternateSelected=true;
   }else{stats.reverted+=stats.retained;stats.retained=0;stats.accepted=0;stats.additions=0;}
  }
 }
 std::stable_sort(result.events.begin(),result.events.end(),[](auto& a,auto& b){return a.timeMs<b.timeMs;});
 result.quality=compareAudio(audio,rendered);
 result.quality.alternateSelected=alternateSelected;result.quality.voiceBandSimilarity=selected.voice;result.quality.baselineVoiceSimilarity=baseline.voice;
 result.quality.trialVoiceSimilarity=trialVoice;result.quality.replacementTrials=stats.tried;result.quality.replacements=alternateSelected?stats.accepted:0;result.quality.vocalAtoms=stats.indexed;
 result.quality.voicedWindows=stats.voiced;result.quality.consonantWindows=stats.consonant;result.quality.voiceAdditions=stats.additions;result.quality.retainedSections=stats.retained;result.quality.revertedSections=stats.reverted;result.quality.trialTimbre=trialTimbre;result.quality.trialEnvelope=trialEnvelope;result.quality.trialRoughness=trialRough;
 result.quality.stressPeak=result.stressPeak;result.quality.bassCompensationDb=10*std::log10(tuning.bassPower);result.quality.textureCorrection=result.textureCorrection;
 std::vector<std::pair<size_t,int>> boundaries;boundaries.reserve(result.events.size()*2);double voiceTime=0;
 for(auto& e:result.events){size_t p=samplePos(e),end=std::min(audio.size(),p+size_t(std::lround(double(e.endMs-e.startMs)*rate/(1000*e.speed))));if(p>=end)continue;boundaries.emplace_back(p,1);boundaries.emplace_back(end,-1);voiceTime+=end-p;}
 std::sort(boundaries.begin(),boundaries.end());int active=0;for(auto [pos,delta]:boundaries){active+=delta;result.quality.peakVoices=std::max(result.quality.peakVoices,active);}
 result.quality.averageVoices=voiceTime/audio.size();
 result.quality.removedEvents=result.removedEvents;result.quality.songEvents=int(songs.size());for(auto& b:bank)if(!b.frameMs)++result.quality.songsScanned;
 for(auto& ev:result.events){double duration=double(ev.endMs-ev.startMs)/ev.speed;result.quality.meanDurationMs+=duration;if(duration>=140)++result.quality.longEvents;if(duration<=80)++result.quality.shortEvents;}
 if(!result.events.empty())result.quality.meanDurationMs/=result.events.size();
 result.quality.rmsErrorDb=20*std::log10(std::max(result.quality.actualRms,1e-12)/std::max(result.quality.targetRms,1e-12));
 result.fit=result.quality.score;
 result.attempts=1;
 result.accepted=!result.events.empty()&&!result.capped;
 if(progress)progress(1,result.quality);
 return result;
}

// AI can propose bounded gain multipliers only. No untrusted source IDs,
// executable code, or direct level edits are accepted from the service.
// Create a bounded, measured set of individual native trigger edits.
// The service selects indices from this list, never arbitrary IDs or coordinates.
std::vector<AIEdit> proposeAI(const Result& r,const Samples& target,const std::vector<Atom>& bank,int round){
 std::vector<AIEdit> output;if(target.empty()||r.events.empty()||r.quality.stemMode)return output;
 SourceMap sources;for(auto& a:bank)sources.try_emplace(a.id,a.source);
 Samples mix(target.size());renderVariant(r,sources,mix,0);
 constexpr size_t section=rate*2;
 struct Region{size_t start;double rank,voice;BandValues ratios;};
 std::vector<Region> regions;
 for(size_t p=0;p<target.size();p+=section){
  size_t end=std::min(target.size(),p+section);double total=0,sim=0,weight=0;BandValues ta{},ma{};
  for(size_t k=p;k<end;k+=rate/10){size_t n=std::min(size_t(rate/10),end-k);auto a=fft(target,k,n),b=fft(mix,k,n);
   auto pa=bandPower(a),pb=bandPower(b);for(int i=0;i<4;++i){ta[i]+=pa[i];ma[i]+=pb[i];}
   double e=0;for(int z=int(300.*fftSize/rate);z<int(6500.*fftSize/rate);++z)e+=a[z];
   double w=std::sqrt(e);sim+=w*voiceSimilarity(a,b);weight+=w;total+=e;
  }
  if(weight<1e-7)continue;double voice=sim/weight;BandValues ratios{};for(int k=0;k<4;++k)ratios[k]=ma[k]/std::max(ta[k],1e-12);
  double rank=(1-voice+.12*std::clamp(1-ratios[3],0.,1.))*std::sqrt(total);
  regions.push_back({p,rank,voice,ratios});
 }
 std::stable_sort(regions.begin(),regions.end(),[](auto& a,auto& b){return a.rank>b.rank;});
 // rotate the selected regions so repeated attempts do not target the same first slice.
 if(regions.size()>6){size_t shift=(size_t(round)*6)%regions.size();std::rotate(regions.begin(),regions.begin()+shift,regions.end());regions.resize(6);}
 std::map<int,std::vector<const Atom*>> index;
 // Uniformly sample the full bank instead of just its first effects.
 size_t stride=std::max(size_t(1),bank.size()/4500);
 for(size_t k=0;k<bank.size();k+=stride){auto& a=bank[k];if(a.frameMs>=40&&a.vocal.voiceShare>.10f&&std::abs(a.pitch)<=10)index[a.frameMs].push_back(&a);}
 for(auto& region:regions){
  std::vector<std::pair<double,size_t>> events;
  for(size_t i=0;i<r.events.size();++i){auto& e=r.events[i];size_t p=samplePos(e);if(e.id>=10000000||e.gain<.012f||p<region.start||p>=region.start+section)continue;
   auto pcm=eventPCM(e,sources);if(pcm.size()<rate/50||pcm.size()>rate/4||p+pcm.size()>target.size())continue;
   auto a=fft(pcm,0,pcm.size());auto t=fft(target,p,pcm.size());
   auto profile=vocalProfile(t);double energy=0;for(int k=int(300.*fftSize/rate);k<int(6500.*fftSize/rate);++k)energy+=t[k];
   double score=std::sqrt(energy)*(1-voiceSimilarity(t,a)+.15)*(.5+profile.voiceShare)*std::sqrt(e.gain);
   events.emplace_back(score,i);
  }
  std::stable_sort(events.begin(),events.end(),[](auto& a,auto& b){return a.first>b.first;});
  if(events.size()>5)events.resize(5);
  for(auto [rank,i]:events){
   auto old=r.events[i];auto original=eventPCM(old,sources);size_t p=samplePos(old);
   size_t start=p>rate/100?p-rate/100:0,end=std::min(target.size(),p+original.size()+rate/40),n=end-start;
   if(n<rate/50)continue;
   Samples actual(mix.begin()+start,mix.begin()+end),without=actual;
   for(size_t k=0;k<original.size()&&p-start+k<n;++k)without[p-start+k]-=old.gain*original[k];
   auto wanted=fft(target,start,n);auto tex=texture(wanted);auto profile=vocalProfile(wanted);auto oldRaw=fft(actual,0,n);auto oldTex=texture(oldRaw);
   double base=localMixLoss(wanted,tex,actual,n,&target,start),baseVoice=speechCost(wanted,oldRaw,profile);
   std::array<AIEdit,4> best{};std::array<double,4> score{};
   auto consider=[&](Event e,int kind){
    if(e.timeMs<0||e.startMs<0||e.endMs>e.sourceDuration||e.endMs<=e.startMs||e.speed<=0)return;
    auto pcm=eventPCM(e,sources);size_t at=samplePos(e);if(pcm.empty()||at<start||at-start+pcm.size()>n)return;
    double ab=0,bb=0;for(size_t k=0;k<pcm.size();++k){double a=target[at+k]-without[at-start+k],b=pcm[k];double da=a-(k?target[at+k-1]-without[at-start+k-1]:0.),db=b-(k?pcm[k-1]:0.);ab+=a*b+.55*da*db;bb+=b*b+.55*db*db;}
    if(bb<1e-10)return;
    double optimal=std::clamp(ab/bb,0.,1.);
    for(double gain:{optimal,double(old.gain),std::min(1.,double(old.gain)*1.12)}){
     if(gain<.008)continue;Samples trial=without;for(size_t k=0;k<pcm.size();++k)trial[at-start+k]+=float(gain)*pcm[k];
     auto raw=fft(trial,0,n);auto tx=texture(raw);
     double rough=std::max(0.,double(tx.flatness[0]-tex.flatness[0]))-std::max(0.,double(oldTex.flatness[0]-tex.flatness[0]));
     if(rough>.003)continue;
     double loss=localMixLoss(wanted,tex,trial,n,&target,start),voice=speechCost(wanted,raw,profile);
     double improvement=(base-loss)+.65*(baseVoice-voice);
     if(loss>base+.0005||voice>baseVoice+.0002||improvement<=std::max(.0008,score[kind]))continue;
     e.gain=float(gain);score[kind]=improvement;
     best[kind]={i,e,int(region.start/section),kind,baseVoice-voice,base-loss,rough,region.voice,region.ratios};
    }
   };
   // Timing, crop duration, and native pitch/source replacement are distinct options.
   for(int dt:{-6,-3,3,6}){auto e=old;e.timeMs+=dt;consider(e,0);}
   for(int d:{-8,-4,4,8}){auto e=old;e.endMs+=int(std::lround(d*e.speed));e.fadeOut=std::min(e.fadeOut,std::max(1,int((e.endMs-e.startMs)/e.speed/2)));consider(e,1);}
   int duration=int(std::lround(original.size()*1000./rate)),frame=duration<56?40:duration<84?72:duration<128?96:160;
   auto spec=transform(frames(target,p,original.size()),0);Spectrum mag{};for(size_t z=0;z<mag.size();++z)mag[z]=std::sqrt(std::max(0.f,spec[z]));double norm=std::sqrt(std::max(dot(mag,mag),1e-12f));
   std::vector<std::pair<double,const Atom*>> shortlist;
   if(auto it=index.find(frame);it!=index.end())for(auto a:it->second){
    if(a->id==old.id&&a->pitch==old.pitch)continue;
    double sim=dot(mag,a->magnitude)/std::max(norm*a->magnitudeNorm,1e-12);
    if(sim<.36||excessTexture(Texture{a->flatness,a->textureShare},tex)>.23)continue;
    double fit=.55*sim+.45*vocalSimilarity(profile,a->vocal);
    if(shortlist.size()<6||fit>shortlist.back().first){shortlist.emplace_back(fit,a);std::stable_sort(shortlist.begin(),shortlist.end(),[](auto& x,auto& y){return x.first>y.first;});if(shortlist.size()>6)shortlist.pop_back();}
   }
   for(auto [fit,a]:shortlist){auto e=old;e.id=a->id;e.pitch=a->pitch;e.speed=a->speed;e.startMs=a->startMs;e.endMs=e.startMs+int(std::lround(duration*e.speed));e.sourceDuration=int(a->source->size()*1000/rate);e.roughness=excessTexture(Texture{a->flatness,a->textureShare},tex);consider(e,a->id==old.id?2:3);}
   for(int k=0;k<4;++k)if(score[k]>0)output.push_back(best[k]);
  }
 }
 std::stable_sort(output.begin(),output.end(),[](auto& a,auto& b){return a.voiceGain+.5*a.lossGain>b.voiceGain+.5*b.lossGain;});
 if(output.size()>48)output.resize(48);
 return output;
}
bool applyAIEditBatch(Result& r,const Samples& target,const std::vector<Atom>& bank,const std::vector<AIEdit>& edits){
 if(edits.empty()||target.empty()||r.quality.stemMode)return false;
 SourceMap sources;for(auto& a:bank)sources.try_emplace(a.id,a.source);
 Samples old(target.size()),trial(target.size());renderVariant(r,sources,old,0);auto candidate=r;
 std::set<size_t> seen;
 for(auto& edit:edits){
  auto i=edit.eventIndex;auto& e=edit.replacement;
  if(i>=r.events.size()||!seen.insert(i).second||!sources.contains(e.id)||e.id>=10000000||r.events[i].id>=10000000||e.timeMs<0||std::abs(e.timeMs-r.events[i].timeMs)>6||e.startMs<0||e.endMs<=e.startMs||e.endMs>int(sources.at(e.id)->size()*1000/rate)||!std::isfinite(e.speed)||e.speed<=0||!std::isfinite(e.gain)||e.gain<0||e.gain>1)return false;
  candidate.events[i]=e;
 }
 renderVariant(candidate,sources,trial,0);protectPeaks(candidate,target,sources,trial,.96f);
 auto before=guardMetrics(target,old),after=guardMetrics(target,trial);
 auto score=[](GuardMetrics const& g){return g.voice+.6*g.timbre+.25*g.envelope-.025*g.voiceLevel-.02*g.volume-2*g.rough;};
 if(score(after)<=score(before)+.000001||after.voice<before.voice-.0002||after.timbre<before.timbre-.001||after.rough>before.rough+.001||after.envelope<before.envelope-.002||after.volume>before.volume+.06)return false;
 auto q=compareAudio(target,trial);auto& keep=candidate.quality;
 keep.target=q.target;keep.actual=q.actual;keep.bandScore=q.bandScore;keep.waveform=q.waveform;keep.score=q.score;keep.timbre=q.timbre;keep.targetPeak=q.targetPeak;keep.actualPeak=q.actualPeak;keep.targetRms=q.targetRms;keep.actualRms=q.actualRms;keep.envelope=q.envelope;keep.multiscale=q.multiscale;keep.targetFlatness=q.targetFlatness;keep.actualFlatness=q.actualFlatness;keep.voiceBandSimilarity=after.voice;keep.rmsErrorDb=20*std::log10(std::max(q.actualRms,1e-12)/std::max(q.targetRms,1e-12));keep.stressPeak=candidate.stressPeak;
 keep.meanDurationMs=0;keep.longEvents=keep.shortEvents=0;std::vector<std::pair<size_t,int>> boundaries;double activeSamples=0;
 for(auto& e:candidate.events){double duration=double(e.endMs-e.startMs)/e.speed;keep.meanDurationMs+=duration;if(duration>=140)++keep.longEvents;if(duration<=80)++keep.shortEvents;size_t p=samplePos(e),end=std::min(target.size(),p+size_t(std::lround(duration*rate/1000)));if(p<end){boundaries.emplace_back(p,1);boundaries.emplace_back(end,-1);activeSamples+=end-p;}}
 keep.meanDurationMs/=candidate.events.size();keep.averageVoices=activeSamples/target.size();std::sort(boundaries.begin(),boundaries.end());int active=0;keep.peakVoices=0;for(auto [pos,d]:boundaries){active+=d;keep.peakVoices=std::max(keep.peakVoices,active);}
 candidate.fit=q.score;r=std::move(candidate);return true;
}

bool applyAIProfile(Result& r,const Samples& target,const std::vector<Atom>& bank,const BandValues& gains){
 if(r.events.empty()||target.empty()||r.quality.stemMode)return false;
 for(auto x:gains)if(!std::isfinite(x)||x<.75||x>1.25)return false;
 SourceMap sources;for(auto& a:bank)sources.try_emplace(a.id,a.source);
 Samples old(target.size()),trial(target.size());renderVariant(r,sources,old,0);
 auto candidate=r;
 for(auto& e:candidate.events){
  if(e.id>=10000000)continue;
  auto pcm=eventPCM(e,sources);if(pcm.empty())continue;
  auto powers=bandPower(fft(pcm,0,std::min(pcm.size(),size_t(fftSize))));
  double total=0,weighted=0;for(int k=0;k<4;++k){total+=powers[k];weighted+=powers[k]*gains[k];}
  if(total>1e-12)e.gain=float(std::clamp(e.gain*weighted/total,0.,1.));
 }
 renderVariant(candidate,sources,trial,0);protectPeaks(candidate,target,sources,trial,.96f);
 auto before=guardMetrics(target,old),after=guardMetrics(target,trial);
 double a=before.voice+.6*before.timbre+.25*before.envelope-.025*before.voiceLevel-.02*before.volume-2*before.rough;
 double c=after.voice+.6*after.timbre+.25*after.envelope-.025*after.voiceLevel-.02*after.volume-2*after.rough;
 if(c<=a+.0004||after.voice<before.voice-.002||after.timbre<before.timbre-.003||after.rough>before.rough+.002||after.envelope<before.envelope-.008||after.volume>before.volume+.15)return false;
 auto q=compareAudio(target,trial);auto& keep=candidate.quality;
 keep.target=q.target;keep.actual=q.actual;keep.bandScore=q.bandScore;keep.waveform=q.waveform;keep.score=q.score;keep.timbre=q.timbre;keep.targetPeak=q.targetPeak;keep.actualPeak=q.actualPeak;keep.targetRms=q.targetRms;keep.actualRms=q.actualRms;keep.envelope=q.envelope;keep.multiscale=q.multiscale;keep.targetFlatness=q.targetFlatness;keep.actualFlatness=q.actualFlatness;keep.voiceBandSimilarity=after.voice;keep.rmsErrorDb=20*std::log10(std::max(q.actualRms,1e-12)/std::max(q.targetRms,1e-12));keep.stressPeak=candidate.stressPeak;
 candidate.fit=q.score;r=std::move(candidate);return true;
}
void normalizeMix(Result& result,const std::vector<float>& mix){
 float peak=0;for(float x:mix)peak=std::max(peak,std::abs(x));
 float gain=.999f/std::max(.999f,peak);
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
