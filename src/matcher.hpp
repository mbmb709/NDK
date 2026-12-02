#pragma once
#include <vector>
#include <array>
#include <cstddef>
#include <memory>
#include <functional>
#include <string>
namespace sfx {
constexpr int rate=24000,bands=192,slices=3,fftSize=4096,wavePoints=512;
using Spectrum=std::array<float,bands*slices>;
using Wave=std::array<float,wavePoints>;
using Speeds=std::array<float,13>;
struct VocalProfile { std::array<float,18> envelope{}; float fundamental=0,periodicity=0,voiceShare=0; };
struct Atom { int id,startMs,endMs,pitch; Spectrum magnitude; float magnitudeNorm; float speed; std::array<float,2> flatness{},textureShare{}; std::shared_ptr<const std::vector<float>> source; int frameMs=96,fadeMs=48; VocalProfile vocal{}; };
struct Event { int id,timeMs,startMs,endMs,lane,pitch,fadeIn,fadeOut; float gain,speed; int sourceDuration; float roughness=0; };
using BandValues=std::array<double,4>;
struct Quality { BandValues target{},actual{},bandScore{}; double waveform=0,score=0,timbre=0,targetPeak=0,actualPeak=0,targetRms=0,actualRms=0,envelope=0,multiscale=0,stressPeak=0,bassCompensationDb=0; std::array<double,2> targetFlatness{},actualFlatness{}; double averageVoices=0; int peakVoices=0; double textureCorrection=0; double rmsErrorDb=0,meanDurationMs=0; int longEvents=0,shortEvents=0,removedEvents=0,songEvents=0,songsScanned=0; bool alternateSelected=false; double voiceBandSimilarity=0,baselineVoiceSimilarity=0,trialVoiceSimilarity=0; int replacementTrials=0,replacements=0,songsMemorySkipped=0,vocalAtoms=0; int voicedWindows=0,consonantWindows=0,voiceAdditions=0,retainedSections=0,revertedSections=0; double trialTimbre=0,trialEnvelope=0,trialRoughness=0; int aiTrials=0,aiAccepted=0,aiResponses=0,aiInvalid=0,aiCandidates=0,aiEdits=0,aiRejected=0,aiHttp=0; std::string aiStatus="not connected"; bool stemMode=false; int vocalTriggers=0,instrumentTriggers=0; double isolatedVoiceSimilarity=0,isolatedVoiceLevelDb=0,isolatedVoiceEnvelope=0; };
struct Tuning { BandValues priority{1,1,1,1}; double waveformWeight=.40; double bassPower=1.; bool cleanTexture=false; bool trueMix=false; bool adaptiveFrames=false; bool rejectRandom=false; bool componentFit=false; };
struct Result { std::vector<Event> events; double fit=0; bool capped=false; Quality quality{}; int attempts=0; bool accepted=false; double stressPeak=0; double textureCorrection=0; int removedEvents=0; };
inline constexpr double requiredQuality=.99;
Quality compareAudio(const std::vector<float>& original,const std::vector<float>& reconstructed);
Result autoMatch(const std::vector<float>& audio,const std::vector<Atom>& bank,int frameMs,int overlapMs,const std::function<void(int,const Quality&)>& progress={});
Result matchStems(const std::vector<float>& vocals,const std::vector<float>& backing,const std::vector<Atom>& bank,int frameMs,int overlapMs);
struct AIEdit { size_t eventIndex=0; Event replacement{}; int section=0,kind=0; double voiceGain=0,lossGain=0,roughDelta=0,segmentVoice=0; BandValues ratios{}; };
std::vector<AIEdit> proposeAI(const Result& result,const std::vector<float>& target,const std::vector<Atom>& bank,int round);
bool applyAIEditBatch(Result& result,const std::vector<float>& target,const std::vector<Atom>& bank,const std::vector<AIEdit>& edits);
bool applyAIProfile(Result& result,const std::vector<float>& target,const std::vector<Atom>& bank,const BandValues& gains);
void addMusic(std::vector<Atom>& bank,int id,std::vector<float> audio);
bool addMusicIfMatching(std::vector<Atom>& bank,int id,std::vector<float> audio,const std::vector<float>& target,size_t memoryLimit,bool& memorySkipped);
Spectrum spectrum(const std::vector<float>& audio,size_t start,size_t length);
void addAtoms(std::vector<Atom>& bank,int id,const std::vector<float>& audio,int frameMs,int overlapMs,const Speeds& speeds,int maxStarts=21);
Result match(const std::vector<float>& audio,const std::vector<Atom>& bank,int frameMs,int layers,int budget,int overlapMs,float headroom,float continuity,const Tuning& tuning={});
void normalizeMix(Result& result,const std::vector<float>& mix);
void renderEvent(std::vector<float>& mix,const std::vector<float>& source,const Event& e);
}
