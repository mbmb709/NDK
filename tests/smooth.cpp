#include "../src/matcher.hpp"
#include <cassert>
#include <cmath>
#include <numbers>
int main(){
 std::vector<float> a(sfx::rate);
 for(size_t i=0;i<a.size();++i)a[i]=.4f*std::sin(2*std::numbers::pi_v<float>*440*i/sfx::rate);
 sfx::Speeds speeds{};for(int i=0;i<13;++i)speeds[i]=std::exp2((i*2-12)/12.f);
 std::vector<sfx::Atom> bank;sfx::addAtoms(bank,1,a,80,18,speeds);
 auto r=sfx::match(a,bank,80,4,0,18,.9f,.18f);
 assert(!r.events.empty()&&!r.capped);
 std::vector<float> mix(a.size());for(auto& e:r.events){assert(e.fadeIn<=18&&e.gain>=0&&e.gain<=1.00001f);sfx::renderEvent(mix,a,e);}
 double energy=0;for(float x:mix){assert(std::isfinite(x));energy+=x*x;}assert(energy>1);
 // A synthetic two-band target must retain some treble energy, not just its loud bass.
 std::vector<float> bass(a.size()),treble(a.size()),target(a.size());
 for(size_t i=0;i<a.size();++i){bass[i]=.45f*std::sin(2*std::numbers::pi_v<float>*120*i/sfx::rate);treble[i]=.12f*std::sin(2*std::numbers::pi_v<float>*2400*i/sfx::rate);target[i]=bass[i]+treble[i];}
 std::vector<sfx::Atom> two;sfx::addAtoms(two,1,bass,96,48,speeds);sfx::addAtoms(two,2,treble,96,48,speeds);
 auto combined=sfx::match(target,two,96,8,0,48,.92f,.12f);
 assert(!combined.events.empty());
 bool stagger=false;for(size_t i=1;i<combined.events.size();++i){int delta=combined.events[i].timeMs-combined.events[i-1].timeMs;if(delta>0&&delta!=24)stagger=true;}assert(stagger);bool high=false;for(auto& e:combined.events)if(e.id==2&&e.gain>.012f)high=true;assert(high);
 auto identical=sfx::compareAudio(target,target);assert(identical.score>=sfx::requiredQuality&&identical.timbre>.999&&identical.multiscale>.999&&identical.envelope>.999);
 std::vector<float> silence(target.size(),0.f);assert(sfx::compareAudio(target,silence).score<sfx::requiredQuality);
 assert(sfx::compareAudio(target,bass).score<sfx::requiredQuality);
 auto reversed=target;for(auto& x:reversed)x=-x;assert(sfx::compareAudio(target,reversed).score<sfx::requiredQuality);
 std::vector<float> exact(.1*sfx::rate,.2f);auto wrong=exact;for(auto& x:wrong)x*=.5f;assert(sfx::compareAudio(exact,wrong).score<sfx::requiredQuality);
 auto single=sfx::autoMatch(target,two,96,48);assert(single.attempts==1);assert(!single.events.empty()&&single.accepted&&!single.capped);assert(single.quality.actualPeak<=.9601&&single.quality.actualPeak<=single.quality.targetPeak*1.12+.001);assert(std::isfinite(single.quality.timbre));assert(single.quality.stressPeak<=.9601&&single.quality.stressPeak<=single.quality.targetPeak*1.12*1.12+.001);assert(single.quality.multiscale>=0&&single.quality.multiscale<=1.00001);
 assert(sfx::bands==192);for(auto& ev:single.events){assert(ev.startMs>=0&&ev.endMs>ev.startMs&&ev.endMs<=ev.sourceDuration);assert(ev.gain>=0&&ev.gain<=1);}
 // A broadband source must have higher measured flatness than a tonal source.
 std::vector<float> noise(a.size());unsigned rng=12345;for(auto& x:noise){rng=rng*1664525u+1013904223u;x=.15f*(float(rng>>8)/8388608.f-1.f);}
 auto noisy=sfx::compareAudio(a,noise);assert(noisy.actualFlatness[0]>noisy.targetFlatness[0]);
 assert(single.quality.peakVoices>0&&single.quality.peakVoices<=35);
 assert(single.quality.textureCorrection>=0&&single.quality.textureCorrection<=.75);
 assert(std::isfinite(single.quality.rmsErrorDb));
 // The new true-mix path must retain useful audible energy and bound native volumes.
 assert(single.quality.actualRms>0.01);
 // Long tonal sections use long native fragments; a transient permits short grains.
 std::vector<sfx::Atom> adaptive;for(int id=1;id<=2;++id){auto& src=id==1?bass:treble;sfx::addAtoms(adaptive,id,src,96,48,speeds,5);sfx::addAtoms(adaptive,id,src,72,24,speeds,5);sfx::addAtoms(adaptive,id,src,160,48,speeds,5);}
 auto longer=sfx::autoMatch(target,adaptive,96,48);
 assert(longer.accepted&&longer.quality.longEvents>0&&longer.quality.meanDurationMs>100);
 assert(longer.quality.peakVoices<=28&&longer.quality.actualRms>0.01);
 // Official song atoms must never be treated as ordinary SFX grains.
 std::vector<float> official(sfx::rate*4);
 for(size_t i=0;i<official.size();++i){double t=double(i)/sfx::rate;official[i]=float(.25*std::sin(2*std::numbers::pi*110*t)+.1*std::sin(2*std::numbers::pi*440*t));}
 std::vector<sfx::Atom> music;sfx::addMusic(music,10001234,official);
 auto song=sfx::autoMatch(official,music,96,48);
 assert(song.accepted&&song.quality.songEvents>0&&song.quality.songsScanned==1);
 for(auto& e:song.events)assert(e.id==10001234&&e.speed==1.f);
 assert(std::isfinite(single.quality.voiceBandSimilarity));
 assert(single.quality.voiceBandSimilarity+1e-8>=single.quality.baselineVoiceSimilarity);
 assert(std::isfinite(single.quality.trialVoiceSimilarity));
 assert(single.quality.vocalAtoms>=0);
 std::vector<sfx::Atom> shortMusic;
 std::vector<float> excerpt(official.begin(),official.begin()+sfx::rate);
 bool memorySkip=false;
 assert(sfx::addMusicIfMatching(shortMusic,10001234,official,excerpt,1024*1024,memorySkip));
 auto shortSong=sfx::autoMatch(excerpt,shortMusic,96,48);
 assert(shortSong.accepted&&shortSong.quality.songEvents>0);
 assert(single.quality.retainedSections>=0&&single.quality.revertedSections>=0);
 assert(single.quality.voiceAdditions>=0);
 assert(std::isfinite(single.quality.trialTimbre));
 std::vector<sfx::Atom> stemBank=adaptive;
 sfx::addAtoms(stemBank,3,treble,40,12,speeds,2);
 auto stems=sfx::matchStems(treble,bass,stemBank,96,48);
 assert(stems.accepted&&stems.quality.stemMode);
 assert(stems.quality.instrumentTriggers>0&&stems.quality.vocalTriggers>0);
 assert(stems.quality.actualPeak<=.961);
 assert(std::isfinite(stems.quality.isolatedVoiceLevelDb));
 auto z=sfx::match(a,bank,80,4,1,18,.9f,.18f);assert(z.capped);
}
