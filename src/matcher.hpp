#pragma once
#include <vector>
#include <array>
#include <cstddef>
namespace sfx {
constexpr int rate=16000, bands=64, fftSize=1024;
using Spectrum=std::array<float,bands>;
struct Atom { int id, startMs, endMs; Spectrum spec; float norm; };
struct Event { int id, timeMs, startMs, endMs, lane; float gain; };
struct Result { std::vector<Event> events; double fit=0; bool capped=false; };
Spectrum spectrum(const std::vector<float>& audio, size_t start, size_t length);
void addAtoms(std::vector<Atom>& bank,int id,const std::vector<float>& audio,int frameMs);
Result match(const std::vector<float>& audio,const std::vector<Atom>& bank,int frameMs,int layers,int budget);
}
