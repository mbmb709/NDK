#include <optional>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#include <poll.h>
#endif
#include <mbedtls/entropy.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/sha256.h>
#include <mbedtls/rsa.h>
#include <ctime>
#include <fstream>
#include <filesystem>
#include <map>
#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <Geode/binding/SFXTriggerGameObject.hpp>
#include <Geode/binding/SongTriggerGameObject.hpp>
#include <Geode/binding/SongInfoObject.hpp>
#include <Geode/binding/MusicDownloadManager.hpp>
#include <Geode/utils/file.hpp>
#include <Geode/utils/general.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/fmod/fmod.hpp>
#include <Geode/ui/Notification.hpp>
#include <Geode/utils/web.hpp>
#include <Geode/ui/Popup.hpp>
#include <future>
#include <chrono>
#include <sstream>
#include <cstdint>
#include "matcher.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <memory>
#include <stdexcept>
#include <thread>
using namespace geode::prelude;
namespace fs=std::filesystem;
namespace {
std::atomic_bool busy=false;
unsigned long long editorSerial=0;
struct System { FMOD::System* p=nullptr; ~System(){if(p)p->release();} };
struct Sound { FMOD::Sound* p=nullptr; ~Sound(){if(p)p->release();} };
std::string utf8(fs::path const& p){auto s=p.u8string();return {reinterpret_cast<const char*>(s.data()),s.size()};}
std::vector<float> decode(FMOD::System* sys,fs::path const& path,int maxSeconds,int stemChannel=-1){
    Sound sound; auto name=utf8(path);
    if(sys->createSound(name.c_str(),FMOD_CREATESTREAM|FMOD_OPENONLY|FMOD_ACCURATETIME,nullptr,&sound.p)!=FMOD_OK || !sound.p)return {};
    FMOD_SOUND_FORMAT fmt; int channels=0,bits=0; float rate=0; unsigned frames=0;
    if(sound.p->getFormat(nullptr,&fmt,&channels,&bits)!=FMOD_OK||sound.p->getDefaults(&rate,nullptr)!=FMOD_OK||sound.p->getLength(&frames,FMOD_TIMEUNIT_PCM)!=FMOD_OK)return {};
    if(stemChannel>=0&&channels!=2)return {};
    if(channels<1||channels>16||rate<1000||rate>384000||bits<8||bits>32||!frames)return {};
    int bytes=bits/8; if(fmt!=FMOD_SOUND_FORMAT_PCM8&&fmt!=FMOD_SOUND_FORMAT_PCM16&&fmt!=FMOD_SOUND_FORMAT_PCM24&&fmt!=FMOD_SOUND_FORMAT_PCM32&&fmt!=FMOD_SOUND_FORMAT_PCMFLOAT)return {};
    unsigned maxFrames=std::min(frames,static_cast<unsigned>(maxSeconds*rate));
    std::vector<unsigned char> data(4096*channels*bytes); std::vector<float> res; res.reserve(size_t(double(maxFrames)*sfx::rate/rate)+1);
    unsigned seen=0; double phase=0; float accum=0; unsigned samples=0;
    while(seen<maxFrames){unsigned wanted=std::min<unsigned>(4096,maxFrames-seen)*channels*bytes,read=0; auto status=sound.p->readData(data.data(),wanted,&read);
        if(status!=FMOD_OK&&status!=FMOD_ERR_FILE_EOF)break;
        for(unsigned i=0;i+channels*bytes<=read;i+=channels*bytes){float sum=0;for(int c=0;c<channels;++c){auto q=data.data()+i+c*bytes;float v=0;
            if(fmt==FMOD_SOUND_FORMAT_PCMFLOAT)std::memcpy(&v,q,4);
            else if(bits==8)v=(int(*q)-128)/128.f;
            else if(bits==16){int16_t t;std::memcpy(&t,q,2);v=t/32768.f;}
            else if(bits==24){int32_t t=q[0]|(q[1]<<8)|(q[2]<<16);if(t&0x800000)t-=0x1000000;v=t/8388608.f;}
            else if(bits==32){int32_t t;std::memcpy(&t,q,4);v=t/2147483648.f;}
            if(std::isfinite(v)&&(stemChannel<0||c==stemChannel))sum+=v;
        }float mono=std::clamp(sum/(stemChannel>=0?1:channels),-1.f,1.f);++seen;accum+=mono;++samples;phase+=sfx::rate;
        if(phase>=rate){res.push_back(accum/samples);phase-=rate;accum=0;samples=0;while(phase>=rate){res.push_back(mono);phase-=rate;}}
        }if(read<wanted)break;}
    return res;
}
// Local diagnostic files contain only reconstructed audio and native SFX data, never the imported source.
void saveDiagnostics(fs::path const& dir,std::map<int,fs::path> const& files,std::vector<sfx::Atom> const& bank,sfx::Result const& result,size_t samples){
 std::error_code ec;fs::create_directories(dir,ec);if(ec)throw std::runtime_error("Cannot create diagnostics directory");
 std::map<int,std::shared_ptr<const std::vector<float>>> sources;for(auto const& b:bank)sources.try_emplace(b.id,b.source);
 std::vector<float> mix(samples,0.f);for(auto const& e:result.events)sfx::renderEvent(mix,*sources.at(e.id),e);
 std::ofstream wav(dir/"reconstructed.wav",std::ios::binary|std::ios::trunc);if(!wav)throw std::runtime_error("Cannot write diagnostic audio");
 auto u16=[&](uint16_t n){char b[2]={char(n),char(n>>8)};wav.write(b,2);};auto u32=[&](uint32_t n){char b[4]={char(n),char(n>>8),char(n>>16),char(n>>24)};wav.write(b,4);};
 uint32_t size=uint32_t(mix.size()*2);wav.write("RIFF",4);u32(size+36);wav.write("WAVEfmt ",8);u32(16);u16(1);u16(1);u32(sfx::rate);u32(sfx::rate*2);u16(2);u16(16);wav.write("data",4);u32(size);
 for(float x:mix)u16(uint16_t(int16_t(std::lround(std::clamp(x,-1.f,1.f)*32767))));wav.close();
 std::ofstream csv(dir/"triggers.csv",std::ios::trunc);csv<<"id,time_ms,start_ms,end_ms,pitch_index,speed,gain,fade_in_ms,fade_out_ms,source_duration_ms\n";
 for(auto const& e:result.events)csv<<e.id<<','<<e.timeMs<<','<<e.startMs<<','<<e.endMs<<','<<e.pitch<<','<<e.speed<<','<<e.gain<<','<<e.fadeIn<<','<<e.fadeOut<<','<<e.sourceDuration<<'\n';csv.close();
 std::ofstream manifest(dir/"library.csv",std::ios::trunc);manifest<<"id,bytes,indexed\n";
 for(auto const& [id,p]:files){ec.clear();auto sz=fs::file_size(p,ec);manifest<<id<<','<<(ec?0:sz)<<','<<(sources.contains(id)?1:0)<<'\n';}manifest.close();
 std::ofstream quality(dir/"quality.csv",std::ios::trunc);quality<<"band,target_energy,reconstructed_energy,score\n";const char* names[]={"bass","low_mid","mid","high"};for(int i=0;i<4;++i)quality<<names[i]<<','<<result.quality.target[i]<<','<<result.quality.actual[i]<<','<<result.quality.bandScore[i]<<'\n';quality<<"waveform,,,"<<result.quality.waveform<<"\noverall,,,"<<result.quality.score<<"\nattempts,,,"<<result.attempts<<"\naccepted,,,"<<result.accepted<<'\n';quality.close();
 // Archive only the diagnostics, not the audio the user selected.
 auto nativeDir=Mod::get()->getSaveDir() / "diagnostics";
 fs::remove(dir/"SFX-diagnostics.zip",ec);
 auto zip=utils::file::Zip::create(nativeDir/"SFX-diagnostics.zip");if(zip.isErr())throw std::runtime_error("Cannot create diagnostics ZIP");
 auto archive=std::move(zip).unwrap();
 for(auto const* name:{"reconstructed.wav","triggers.csv","library.csv","quality.csv"}){auto added=archive.addFrom(nativeDir/name);if(added.isErr())throw std::runtime_error("Cannot add diagnostics file");}
 // Include only used native effects in this local, user-exported diagnostic archive.
 // Never include the imported source file, and never upload anything automatically.
 std::set<int> used;for(auto const& e:result.events)used.insert(e.id);
 fs::create_directories(dir/"sfx",ec);
 for(int id:used){
  auto found=files.find(id);if(found==files.end())continue;
  auto name="s"+std::to_string(id)+".ogg";auto local=dir/"sfx"/name;
  ec.clear();fs::copy_file(found->second,local,fs::copy_options::overwrite_existing,ec);
  if(ec){log::warn("Could not copy diagnostic SFX {}",id);continue;}
  auto added=archive.addFrom(nativeDir/"sfx"/name.c_str(),"sfx");
  fs::remove(local,ec);
  if(added.isErr())log::warn("Could not archive diagnostic SFX {}",id);
 }
}
std::string frequencyReport(sfx::Quality const& q,size_t inserted,size_t planned){
 double t=0,r=0;for(int i=0;i<4;++i){t+=q.target[i];r+=q.actual[i];}
 auto pct=[](double x,double total){return total>0?100*x/total:0.;};
 auto row=[&](const char* name,double x,double y){
  const double a=pct(x,t),b=pct(y,r);
  // Same spectral scaling for both files; energy ratio also describes absolute level.
  std::string level=(x>1e-15&&y>1e-15)?fmt::format("{:+.2f} dB",10*std::log10(y/x)):"N/A (silent band)";
  return fmt::format("{}: original {:.2f}% | reconstructed {:.2f}% | difference {:+.2f} pp | energy level {}\n",name,a,b,b-a,level);
 };
 std::string report=fmt::format("SFX Rebuilder v0.1.30\nLocal vocal recovery / section validation\nTriggers inserted: {} / {}\nAnalysis: mono, 24 kHz; simulated SFX mix, not recorded in-game playback.\nFrequency energy distribution (each file totals 100%):\n",inserted,planned);
 report+=row("Bass (<150 Hz)",q.target[0],q.actual[0]);
 report+=row("Mid (150-2000 Hz)",q.target[1]+q.target[2],q.actual[1]+q.actual[2]);
 report+=row("High (2000-12000 Hz)",q.target[3],q.actual[3]);
 report+=fmt::format("\nAdaptive playback compensation: bass target {:+.2f} dB (experimental).\nDetailed middle bands:\n",q.bassCompensationDb);
 report+=row("Low-mid (150-500 Hz)",q.target[1],q.actual[1]);
 report+=row("Mid (500-2000 Hz)",q.target[2],q.actual[2]);
 report+=fmt::format("Strict waveform/frequency score: {:.2f}% (not perceptual similarity)\n",q.score*100);
 report+=fmt::format("Detailed spectral magnitude similarity: {:.2f}% (not perceptual similarity)\nPeak: original {:.3f} | reconstructed {:.3f}\nRMS: original {:.4f} | reconstructed {:.4f}\n",100*q.timbre,q.targetPeak,q.actualPeak,q.targetRms,q.actualRms);
 report+=fmt::format("Multiscale spectral similarity: {:.2f}%\n20 ms RMS envelope similarity: {:.2f}%\nPeak with simulated trigger timing jitter: {:.3f}\n",100*q.multiscale,100*q.envelope,q.stressPeak);
 report+=fmt::format("Spectral flatness (energy-weighted, 50 ms windows; lower is more tonal):\n300-3000 Hz: original {:.4f} | reconstructed {:.4f}\n2000-8000 Hz: original {:.4f} | reconstructed {:.4f}\nSimultaneous SFX: mean {:.1f} | max {}\nSelected texture correction strength: {:.2f}\n",q.targetFlatness[0],q.actualFlatness[0],q.targetFlatness[1],q.actualFlatness[1],q.averageVoices,q.peakVoices,q.textureCorrection);
 report+=fmt::format("RMS level difference: {:+.2f} dB (simulated)\nNative SFX and official songs: exact source audio reproduction is not guaranteed.\n",q.rmsErrorDb);
 report+=fmt::format("Adaptive fragments: 72 / 160 ms, 96 ms fallback\nMean duration: {:.1f} ms | long: {} | short: {}\n",q.meanDurationMs,q.longEvents,q.shortEvents);
 report+=fmt::format("Random-effect filter: {} redundant SFX removed after mix validation\nOfficial songs scanned: {} | Song Triggers: {}\n",q.removedEvents,q.songsScanned,q.songEvents);
 report+=fmt::format("Vocal profile: spectral envelope / harmonic spacing (not phoneme recognition)\nSelected: {}\nVoice-band spectral similarity 300-3500 Hz: {:.2f}% | baseline {:.2f}%\n",q.alternateSelected?"locally validated vocal recovery":"v0.1.21 baseline",100*q.voiceBandSimilarity,100*q.baselineVoiceSimilarity);
 report+=fmt::format("Vocal index representatives: {}\nReplacement trials: {} | retained: {}\nTrial voice-band similarity: {:.2f}%\nOfficial song memory skips: {} | searched local 2000 / 800 ms fragments\n",q.vocalAtoms,q.replacementTrials,q.replacements,100*q.trialVoiceSimilarity,q.songsMemorySkipped);
 report+=fmt::format("Speech-like windows: voiced {} | unvoiced/transient {} (not recognized phonemes)\nRetained voice-gap SFX: {} | sections retained {} | reverted {}\nTrial spectral {:.2f}% | envelope {:.2f}% | excess flatness {:.4f}\n",q.voicedWindows,q.consonantWindows,q.voiceAdditions,q.retainedSections,q.revertedSections,100*q.trialTimbre,100*q.trialEnvelope,q.trialRoughness);
 if(q.stemMode)report+=fmt::format("AI-separated input: vocals left / accompaniment right\nIndependent vocal triggers: {} | accompaniment triggers: {}\nIsolated vocal spectral similarity: {:.2f}% | envelope: {:.2f}% | level: {:+.2f} dB\nVocal fragments: 40 ms (72 ms fallback); native audio only\n",q.vocalTriggers,q.instrumentTriggers,100*q.isolatedVoiceSimilarity,100*q.isolatedVoiceEnvelope,q.isolatedVoiceLevelDb);
 else report+="AI stems not supplied: standard v0.1.25 reconstruction. Import a .sfxstems.wav file prepared using the external separator.\n";
 report+=fmt::format("ChatGPT AI requests: {} | completed text responses: {} | invalid: {} | last HTTP: {}\nLocal native candidate edits: {} | accepted rounds: {} | applied edits: {} | rejected edits: {}\nAI status: {} (numeric diagnostics only)\n",q.aiTrials,q.aiResponses,q.aiInvalid,q.aiHttp,q.aiCandidates,q.aiAccepted,q.aiEdits,q.aiRejected,q.aiStatus);
 if(inserted!=planned)report+="Warning: insertion count differs; spectral values describe the planned mix.\n";
 return report;
}
void notice(std::string const& msg){FLAlertLayer::create("SFX Rebuilder",msg.c_str(),"OK")->show();}
int idFor(fs::path const& file){auto s=file.stem().string();if(s.empty()||s[0]!='s')return 0;s.erase(0,1);if(s.empty()||s.size()>8||!std::all_of(s.begin(),s.end(),[](char c){return c>='0'&&c<='9';}))return 0;return std::stoi(s);}
std::map<int,fs::path> scan(fs::path const& path){std::map<int,fs::path> out;std::error_code ec;if(!fs::is_directory(path,ec))return out;for(fs::directory_iterator it(path,fs::directory_options::skip_permission_denied,ec),end;it!=end&&!ec;it.increment(ec)){if(it->is_regular_file(ec)&&it->path().extension()==".ogg"){int id=idFor(it->path());if(id>0)out[id]=it->path();}ec.clear();}return out;}
}

// Explicit opt-in; credential exists in memory only. Never log request bodies,
// authentication headers, or service error bodies. No backend-api requests.
std::string aiToken,aiModel;
int aiGeneration=0;
#include "chatgpt_auth.inc"

struct AIReply{std::string text,status;int http=0;};
AIReply readSSE(std::string const& body,int http){
 AIReply r;r.http=http;r.status="incomplete stream";bool completed=false;
 std::istringstream lines(body);std::string line;
 while(std::getline(lines,line)){if(!line.starts_with("data:"))continue;auto j=matjson::parse(line.substr(5));if(j.isErr())continue;auto e=j.unwrap();auto type=e["type"].asString().unwrapOr("");
  if(type=="response.output_text.delta")r.text+=e["delta"].asString().unwrapOr("");
  if(type=="response.completed")completed=true;
  if(type=="response.failed"||type=="response.incomplete"||type=="error"){r.status=type;r.text.clear();return r;}
  if(r.text.size()>16000){r.status="response too long";r.text.clear();return r;}
 }
 if(completed&&!r.text.empty())r.status="completed";else{r.text.clear();if(completed)r.status="completed without text";}
 return r;
}
AIReply askAI(std::string const& token,std::string const& model,std::string const& prompt){
 auto promise=std::make_shared<std::promise<AIReply>>();auto future=promise->get_future();
 geode::queueInMainThread([promise,token,model,prompt]{
  auto body=matjson::makeObject({{"model",model},{"store",false},{"stream",true},{"instructions","Choose safe candidate indices for native audio reconstruction. Output only a JSON array of integer indices."},{"input",matjson::Value::array()}});
  body["input"].push(matjson::makeObject({{"role","user"},{"content",prompt}}));
  auto req=utils::web::WebRequest();req.header("Authorization","Bearer "+token).header("Content-Type","application/json").followRedirects(false).bodyJSON(body);
  async::spawn(req.post("https://api.openai.com/v1/responses"),[promise](utils::web::WebResponse resp){try{
   int http=resp.code();if(http==200)promise->set_value(readSSE(resp.string().unwrapOr(""),http));else{
    std::string status=http==401?"authorization expired or invalid":http==403?"plan permission denied":http==429?"rate or usage limit":http==400?"request rejected":http>=500?"server error":"transport or HTTP error";
    // Only allow known server error codes into the report; no credential/error body logging.
    auto j=resp.json();if(j.isOk()){auto e=j.unwrap()["error"];auto code=e["code"].asString().unwrapOr("");if(code=="invalid_request_error"||code=="model_not_found"||code=="insufficient_quota"||code=="rate_limit_exceeded"||code=="invalid_api_key"||code=="unsupported_model")status+=" ("+code+")";}
    promise->set_value({"",status,http});
   }
  }catch(...){try{promise->set_value({"","response parsing error",0});}catch(...){}}});
 });
 if(future.wait_for(std::chrono::seconds(120))!=std::future_status::ready)return {"","timeout",0};
 return future.get();
}
void optimizeAI(sfx::Result& result,std::vector<float> const& target,std::vector<sfx::Atom> const& bank,std::string const& token,std::string const& model){
 if(token.empty()||model.empty()||result.events.empty()||result.quality.stemMode)return;
 result.quality.aiStatus="searching local candidates";
 std::string history;int noProgress=0;
 for(int attempt=0;attempt<5&&noProgress<3;++attempt){
  auto choices=sfx::proposeAI(result,target,bank,attempt);result.quality.aiCandidates+=int(choices.size());
  if(choices.empty()){result.quality.aiStatus="no locally improving candidates";++noProgress;continue;}
  auto& q=result.quality;
  std::string prompt="Select at most 12 of these independently tested candidate edits. Do not select multiple edits for the same event. Prioritize improved vocal structure and high frequency clarity without harming rhythm or introducing random effects. Positive voice/loss improvements are better; positive roughness delta is worse. Return only a JSON array of candidate indices, or [] if none. No invented indices. Audio is not sent. Section number is a 2s time block; four ratios represent reconstructed/original bass, low-mid, mid, high energy. ";
  prompt+=fmt::format("Round {}. Global spectral {:.4f}, voice {:.4f}, envelope {:.4f}, RMS dB {:.3f}. Previous results: {}\n",attempt+1,q.timbre,q.voiceBandSimilarity,q.envelope,q.rmsErrorDb,history);
  const char* kinds[]={"timing","duration","pitch","replace"};
  for(size_t i=0;i<choices.size();++i){auto& x=choices[i];auto& old=result.events[x.eventIndex];auto& e=x.replacement;
   prompt+=fmt::format("{} event {} section {} {} old id/pitch/ms {}/{}/{} -> {}/{}/{} crop {}-{} gain {:.3f}; local voice {:.4f} loss {:.4f} rough {:.4f}; section voice {:.3f}; ratios {:.3f} {:.3f} {:.3f} {:.3f}\n",i,x.eventIndex,x.section,kinds[x.kind],old.id,old.pitch,old.timeMs,e.id,e.pitch,e.timeMs,e.startMs,e.endMs,e.gain,x.voiceGain,x.lossGain,x.roughDelta,x.segmentVoice,x.ratios[0],x.ratios[1],x.ratios[2],x.ratios[3]);
  }
  ++result.quality.aiTrials;auto answer=askAI(token,model,prompt);result.quality.aiHttp=answer.http;result.quality.aiStatus=answer.status;
  if(answer.text.empty())break;
  ++result.quality.aiResponses;
  auto parsed=matjson::parse(answer.text);if(parsed.isErr()){++result.quality.aiInvalid;++noProgress;result.quality.aiStatus="invalid JSON from model";continue;}
  auto arr=parsed.unwrap().asArray();if(arr.isErr()||arr.unwrap().size()>12){++result.quality.aiInvalid;++noProgress;result.quality.aiStatus="invalid candidate list";continue;}
  std::set<size_t> used;std::vector<sfx::AIEdit> edits;bool valid=true;
  for(auto& item:arr.unwrap()){auto n=item.asDouble();if(n.isErr()||!std::isfinite(n.unwrap())||n.unwrap()<0||n.unwrap()>=choices.size()||std::floor(n.unwrap())!=n.unwrap()){valid=false;break;}auto x=choices[size_t(n.unwrap())];if(!used.insert(x.eventIndex).second){valid=false;break;}edits.push_back(x);}
  if(!valid){++result.quality.aiInvalid;++noProgress;result.quality.aiStatus="invalid or duplicate candidate index";continue;}
  if(edits.empty()){++noProgress;result.quality.aiStatus="model selected no edits";history+=" model selected none.";continue;}
  int accepted=0;
  if(sfx::applyAIEditBatch(result,target,bank,edits))accepted=int(edits.size());
  else for(auto& x:edits){if(sfx::applyAIEditBatch(result,target,bank,{x}))++accepted;}
  result.quality.aiEdits+=accepted;result.quality.aiRejected+=int(edits.size())-accepted;
  if(accepted){++result.quality.aiAccepted;noProgress=0;result.quality.aiStatus="validated local corrections";}else{++noProgress;result.quality.aiStatus="rejected by local mix validation";}
  history+=fmt::format(" round {}: {}/{} edits accepted.",attempt+1,accepted,edits.size());
 }
 std::stable_sort(result.events.begin(),result.events.end(),[](auto& a,auto& b){return a.timeMs<b.timeMs;});
}


class $modify(SFXRebuilderUI, EditorUI) {
    struct Fields { unsigned long long serial=0; };
    bool init(LevelEditorLayer* layer){if(!EditorUI::init(layer))return false;m_fields->serial=++editorSerial;
        auto menu=CCMenu::create();menu->setID("sfx-rebuilder-menu"_spr);auto size=CCDirector::sharedDirector()->getWinSize();menu->setPosition({size.width-54.f,size.height-45.f});
        auto sprite=ButtonSprite::create("SFX Import");sprite->setScale(.55f);auto button=CCMenuItemSpriteExtra::create(sprite,this,menu_selector(SFXRebuilderUI::onImport));menu->addChild(button);button->setPosition({0,0});auto exportSprite=ButtonSprite::create("SFX Debug");exportSprite->setScale(.48f);auto exportButton=CCMenuItemSpriteExtra::create(exportSprite,this,menu_selector(SFXRebuilderUI::onExport));exportButton->setPosition({0,-24});menu->addChild(exportButton);auto aiSprite=ButtonSprite::create("Connect ChatGPT");aiSprite->setScale(.48f);auto aiButton=CCMenuItemSpriteExtra::create(aiSprite,this,menu_selector(SFXRebuilderUI::onAI));aiButton->setPosition({0,-48});menu->addChild(aiButton);addChild(menu,100);return true;}
    void onAI(CCObject*){configureAI();}
    void onExport(CCObject*){
        auto dir=fs::u8path(std::string(Mod::get()->getSaveDir().string()))/"diagnostics";
        auto source=dir/"SFX-diagnostics.zip";std::error_code ec;if(busy){notice("An import is running.");return;}if(!fs::is_regular_file(source,ec)){notice("Import audio once before exporting diagnostics.");return;}
        utils::file::FilePickOptions options;options.filters.push_back({"ZIP archive",{"*.zip"}});
        async::spawn(utils::file::pick(utils::file::PickMode::SaveFile,std::move(options)),[source](utils::file::PickResult result){
            if(!result.isOk())return;auto selected=result.unwrap();if(!selected)return;auto target=fs::u8path(std::string(selected->string()));if(target.extension()!=".zip")target+=".zip";
            std::error_code ec;fs::copy_file(source,target,fs::copy_options::overwrite_existing,ec);if(ec)notice("Could not save diagnostics: "+ec.message());else notice("Diagnostics saved: "+utf8(target));
        });
    }
    void onImport(CCObject*){
        if(busy.exchange(true)){notice("An import is already running.");return;}
        if(m_editorLayer->m_isPlatformer){busy=false;notice("Classic levels only in this version.");return;}
        auto serial=m_fields->serial;auto diagnostics=fs::u8path(std::string(Mod::get()->getSaveDir().string()))/"diagnostics";
        auto manager=MusicDownloadManager::sharedState();
        std::map<int,fs::path> musicFiles;
        if(auto downloaded=manager->getDownloadedSongs())for(unsigned i=0;i<downloaded->count();++i){
            auto info=static_cast<SongInfoObject*>(downloaded->objectAtIndex(i));
            if(!info||info->m_songID<10000000||info->m_isBlocked||!manager->getMusicObject(info->m_songID))continue;
            auto p=manager->pathForSong(info->m_songID);auto f=fs::u8path(std::string(p.c_str()));std::error_code ec;
            if(fs::is_regular_file(f,ec))musicFiles.emplace(info->m_songID,f);
        }
        auto path=manager->pathForSFX(1);fs::path library=fs::u8path(std::string(path.c_str())).parent_path();
        constexpr int frame=96,layers=8,budget=0,overlap=48;constexpr double offset=0;constexpr float headroom=.92f,continuity=.12f;sfx::Speeds speeds{};for(int i=0;i<13;++i)speeds[i]=FMODAudioEngine::pitchForIdx(i*2-12);
        utils::file::FilePickOptions options;options.filters.push_back({"Audio / Video",{"*.mp3","*.wav","*.ogg","*.flac","*.mp4","*.m4a","*.aac","*.aiff","*.webm"}});
        async::spawn(utils::file::pick(utils::file::PickMode::OpenFile,std::move(options)),[serial,library,frame,layers,budget,offset,overlap,headroom,continuity,speeds,diagnostics,musicFiles=std::move(musicFiles),token=aiToken,model=aiModel](utils::file::PickResult result){
            if(!result.isOk()){busy=false;notice("File picker failed.");return;}auto selected=result.unwrap();if(!selected){busy=false;return;}
            if(serial!=editorSerial||!EditorUI::get()){busy=false;return;}
            log::info("SFX cache: {}",utf8(library));auto files=scan(library);if(files.empty()&&musicFiles.empty()){busy=false;notice("No local SFX or official songs found. Download audio in GD first. Cache: "+utf8(library));return;}
            Notification::create("Analysing audio and local SFX...",NotificationIcon::Info)->show();
            std::thread([serial,files=std::move(files),musicFiles=std::move(musicFiles),selected=fs::u8path(std::string(selected->string())),frame,layers,budget,offset,overlap,headroom,continuity,speeds,diagnostics,token=std::move(token),model=std::move(model)]() mutable {
                try{
                    System sys;if(FMOD::System_Create(&sys.p)!=FMOD_OK||!sys.p||sys.p->setOutput(FMOD_OUTPUTTYPE_NOSOUND_NRT)!=FMOD_OK||sys.p->init(32,FMOD_INIT_NORMAL,nullptr)!=FMOD_OK)throw std::runtime_error("Cannot initialise audio decoder.");
                    bool stemMode=utf8(selected.filename()).ends_with(".sfxstems.wav");
                    std::vector<float> vocals,backing,target;
                    if(stemMode){
                     vocals=decode(sys.p,selected,601,0);backing=decode(sys.p,selected,601,1);
                     if(vocals.empty()||vocals.size()!=backing.size())throw std::runtime_error("Invalid SFX stems WAV: expected 2 channels, vocals left and accompaniment right.");
                     target.resize(vocals.size());for(size_t k=0;k<target.size();++k)target[k]=vocals[k]+backing[k];
                    }else target=decode(sys.p,selected,601);if(target.empty())throw std::runtime_error("Unsupported audio codec. Convert the file to WAV.");if(target.size()>600*sfx::rate)throw std::runtime_error("Maximum import duration is 10 minutes.");
                    std::vector<sfx::Atom> bank;int decoded=0;for(auto const& [id,p]:files){auto audio=decode(sys.p,p,120);if(!audio.empty()){++decoded;sfx::addAtoms(bank,id,audio,frame,overlap,speeds,7);sfx::addAtoms(bank,id,audio,72,24,speeds,7);sfx::addAtoms(bank,id,audio,160,48,speeds,8);
                     if(stemMode&&bank.size()<84000){sfx::addAtoms(bank,id,audio,40,12,speeds,2);}
                    }}
                    int scannedSongs=0,skippedSongs=0;for(auto const& [id,p]:musicFiles){
                     auto audio=decode(sys.p,p,600);if(audio.empty())continue;++scannedSongs;bool skipped=false;
                     sfx::addMusicIfMatching(bank,id,std::move(audio),stemMode?backing:target,96ull*1024*1024,skipped);if(skipped)++skippedSongs;
                    }
                    if(bank.empty())throw std::runtime_error("Could not decode any native audio in the library.");
                    auto result=stemMode?sfx::matchStems(vocals,backing,bank,frame,overlap):sfx::autoMatch(target,bank,frame,overlap,[serial](int attempt,const sfx::Quality& q){
                        log::info("Auto Quality attempt {}: overall {:.3f}%, waveform {:.3f}%, bands {:.3f}/{:.3f}/{:.3f}/{:.3f}%",attempt,100*q.score,100*q.waveform,100*q.bandScore[0],100*q.bandScore[1],100*q.bandScore[2],100*q.bandScore[3]);
                        geode::queueInMainThread([serial,attempt,q]{if(EditorUI::get()&&serial==editorSerial)Notification::create(fmt::format("Reconstruction {} complete: {:.2f}%",attempt,q.score*100),NotificationIcon::Info)->show();});
                    });if(!stemMode&&!token.empty())optimizeAI(result,target,bank,token,model);result.quality.songsScanned=scannedSongs;result.quality.songsMemorySkipped=skippedSongs;if(result.capped)throw std::runtime_error("Trigger budget exceeded. No objects were inserted.");
                    try{saveDiagnostics(diagnostics,files,bank,result,target.size());}catch(std::exception const& e){log::warn("SFX diagnostic export failed: {}",e.what());}
                    geode::queueInMainThread([serial,result=std::move(result),decoded,offset,diagnostics]() mutable {
                        busy=false;auto ui=EditorUI::get();if(!ui||serial!=editorSerial)return;
                        auto layer=ui->m_editorLayer;if(!layer||layer->m_isPlatformer)return;
                        if(result.events.empty()){notice("No audible matching segments found.");return;}
                        // Populate real SFX fields, not guessed numeric serialization keys.
                        std::string objects;objects.reserve(60000);size_t count=0;std::vector<sfx::Event> pending;
                        auto flush=[&]{
                            if(pending.empty())return;
                            auto inserted=layer->createObjectsFromString(objects.c_str(),false,false);
                            if(inserted){
                                for(unsigned i=0;i<inserted->count()&&i<pending.size();++i){
                                    auto obj=static_cast<SFXTriggerGameObject*>(inserted->objectAtIndex(i));auto const& e=pending[i];
                                    obj->m_soundID=e.id;obj->m_speed=e.pitch;obj->m_pitchIndex=0;
                                    obj->m_volume=e.gain;obj->m_start=e.startMs;obj->m_end=e.endMs;
                                    obj->m_fadeIn=e.fadeIn;obj->m_fadeOut=e.fadeOut;obj->m_soundDuration=e.sourceDuration;
                                    if(e.id>=10000000){auto song=static_cast<SongTriggerGameObject*>(obj);song->m_songChannel=1;song->m_prep=false;song->m_loadPrep=false;song->m_dontReset=false;}
                                    obj->m_loop=false;obj->m_unique=false;obj->m_override=false;obj->m_preload=false;obj->m_minInterval=0;
                                    ++count;
                                }
                            }
                            objects.clear();pending.clear();
                        };
                        for(auto const& e:result.events){auto p=layer->posForTime(float(offset+e.timeMs/1000.));objects+=fmt::format("1,{},2,{:.3f},3,{:.3f},392,{};",e.id>=10000000?1934:3602,p.x,150.f+30.f*e.lane,e.id);pending.push_back(e);if(pending.size()>=500)flush();}
                        flush();layer->dirtifyTriggers();
                        auto report=frequencyReport(result.quality,count,result.events.size());
                        bool copied=utils::clipboard::write(report.c_str());
                        log::info("{}",report);
                        // Do not open a modal: long reports can hide the OK button on mobile.
                        Notification::create(fmt::format("{} audio triggers added. {}",count,copied?"Report copied.":"Copy failed; see SFX Debug."),NotificationIcon::Info)->show();
                    });
                }catch(std::exception const& e){std::string message=e.what();geode::queueInMainThread([serial,message]{busy=false;if(EditorUI::get()&&serial==editorSerial)notice(message);});}
            }).detach();
        });
    }
};
