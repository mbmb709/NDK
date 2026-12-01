#pragma once
#include <vector>
#include <array>
#include <cstddef>
namespace sfx {
constexpr int rate=24000,bands=80,slices=3,fftSize=2048,wavePoints=256;
using Spectrum=std::array<float,bands*slices>;
using Wave=std::array<float,wavePoints>;
using Speeds=std::array<float,13>;
struct Atom { int id,startMs,endMs,pitch; Spectrum spec; float norm; Wave wave; float waveNorm; float speed; };
struct Event { int id,timeMs,startMs,endMs,lane,pitch,fadeIn,fadeOut; float gain,speed; };
struct Result { std::vector<Event> events; double fit=0; bool capped=false; };
Spectrum spectrum(const std::vector<float>& audio,size_t start,size_t length);
void addAtoms(std::vector<Atom>& bank,int id,const std::vector<float>& audio,int frameMs,int overlapMs,const Speeds& speeds);
Result match(const std::vector<float>& audio,const std::vector<Atom>& bank,int frameMs,int layers,int budget,int overlapMs,float headroom,float continuity);
void renderEvent(std::vector<float>& mix,const std::vector<float>& source,const Event& e);
}
