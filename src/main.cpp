#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <Geode/utils/file.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/fmod/fmod.hpp>
#include <Geode/ui/Notification.hpp>
#include <cstdint>
#include "matcher.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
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
std::vector<float> decode(FMOD::System* sys,fs::path const& path,int maxSeconds){
    Sound sound; auto name=utf8(path);
    if(sys->createSound(name.c_str(),FMOD_CREATESTREAM|FMOD_OPENONLY|FMOD_ACCURATETIME,nullptr,&sound.p)!=FMOD_OK || !sound.p)return {};
    FMOD_SOUND_FORMAT fmt; int channels=0,bits=0; float rate=0; unsigned frames=0;
    if(sound.p->getFormat(nullptr,&fmt,&channels,&bits)!=FMOD_OK||sound.p->getDefaults(&rate,nullptr)!=FMOD_OK||sound.p->getLength(&frames,FMOD_TIMEUNIT_PCM)!=FMOD_OK)return {};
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
            if(std::isfinite(v))sum+=v;
        }float mono=std::clamp(sum/channels,-1.f,1.f);++seen;accum+=mono;++samples;phase+=sfx::rate;
        if(phase>=rate){res.push_back(accum/samples);phase-=rate;accum=0;samples=0;while(phase>=rate){res.push_back(mono);phase-=rate;}}
        }if(read<wanted)break;}
    return res;
}
void writePreview(fs::path const& path,std::vector<float> const& samples){
 std::ofstream out(path,std::ios::binary|std::ios::trunc);if(!out)throw std::runtime_error("Cannot write preview WAV");
 auto u16=[&](uint16_t n){char b[2]={char(n),char(n>>8)};out.write(b,2);};
 auto u32=[&](uint32_t n){char b[4]={char(n),char(n>>8),char(n>>16),char(n>>24)};out.write(b,4);};
 uint32_t size=uint32_t(samples.size()*2);out.write("RIFF",4);u32(size+36);out.write("WAVEfmt ",8);u32(16);u16(1);u16(1);u32(sfx::rate);u32(sfx::rate*2);u16(2);u16(16);out.write("data",4);u32(size);
 float peak=0;for(float x:samples)peak=std::max(peak,std::abs(x));float gain=.95f/std::max(.95f,peak);
 for(float x:samples)u16(uint16_t(int16_t(std::lround(std::clamp(x*gain,-1.f,1.f)*32767))));
 if(!out)throw std::runtime_error("Preview WAV write failed");
}
void notice(std::string const& msg){FLAlertLayer::create("SFX Rebuilder",msg.c_str(),"OK")->show();}
int idFor(fs::path const& file){auto s=file.stem().string();if(s.empty()||s[0]!='s')return 0;s.erase(0,1);if(s.empty()||s.size()>8||!std::all_of(s.begin(),s.end(),[](char c){return c>='0'&&c<='9';}))return 0;return std::stoi(s);}
std::map<int,fs::path> scan(fs::path const& path){std::map<int,fs::path> out;std::error_code ec;if(!fs::is_directory(path,ec))return out;for(fs::directory_iterator it(path,fs::directory_options::skip_permission_denied,ec),end;it!=end&&!ec;it.increment(ec)){if(it->is_regular_file(ec)&&it->path().extension()==".ogg"){int id=idFor(it->path());if(id>0)out[id]=it->path();}ec.clear();}return out;}
}
class $modify(SFXRebuilderUI, EditorUI) {
    struct Fields { unsigned long long serial=0; };
    bool init(LevelEditorLayer* layer){if(!EditorUI::init(layer))return false;m_fields->serial=++editorSerial;
        auto menu=CCMenu::create();menu->setID("sfx-rebuilder-menu"_spr);auto size=CCDirector::sharedDirector()->getWinSize();menu->setPosition({size.width-54.f,size.height-45.f});
        auto sprite=ButtonSprite::create("SFX Import");sprite->setScale(.55f);auto button=CCMenuItemSpriteExtra::create(sprite,this,menu_selector(SFXRebuilderUI::onImport));menu->addChild(button);addChild(menu,100);return true;}
    void onImport(CCObject*){
        if(busy.exchange(true)){notice("An import is already running.");return;}
        if(m_editorLayer->m_isPlatformer){busy=false;notice("Classic levels only in this version.");return;}
        auto serial=m_fields->serial;
        auto path=MusicDownloadManager::sharedState()->pathForSFX(1);fs::path library=fs::u8path(std::string(path.c_str())).parent_path();
        auto settings=Mod::get();int frame=int(settings->getSettingValue<int64_t>("quality-frame-ms")),layers=int(settings->getSettingValue<int64_t>("quality-layers")),budget=int(settings->getSettingValue<int64_t>("trigger-limit"));double offset=settings->getSettingValue<double>("offset");int overlap=int(settings->getSettingValue<int64_t>("smooth-overlap"));float headroom=float(settings->getSettingValue<double>("smooth-headroom")),continuity=float(settings->getSettingValue<double>("smooth-continuity"));bool previewOnly=settings->getSettingValue<bool>("phase-preview-only");int maxSeconds=int(settings->getSettingValue<int64_t>("phase-max-seconds"));sfx::Speeds speeds{};for(int i=0;i<13;++i)speeds[i]=FMODAudioEngine::pitchForIdx(i*2-12);auto previewPath=fs::u8path(std::string(settings->getSaveDir().string()))/"SFX-preview.wav";
        utils::file::FilePickOptions options;options.filters.push_back({"Audio / Video",{"*.mp3","*.wav","*.ogg","*.flac","*.mp4","*.m4a","*.aac","*.aiff","*.webm"}});
        async::spawn(utils::file::pick(utils::file::PickMode::OpenFile,std::move(options)),[serial,library,frame,layers,budget,offset,overlap,headroom,continuity,previewOnly,maxSeconds,speeds,previewPath](utils::file::PickResult result){
            if(!result.isOk()){busy=false;notice("File picker failed.");return;}auto selected=result.unwrap();if(!selected){busy=false;return;}
            if(serial!=editorSerial||!EditorUI::get()){busy=false;return;}
            log::info("SFX cache: {}",utf8(library));auto files=scan(library);if(files.empty()){busy=false;notice("No local SFX found. Download some SFX in GD first. Cache: "+utf8(library));return;}
            Notification::create("Analysing audio and local SFX...",NotificationIcon::Info)->show();
            std::thread([serial,files=std::move(files),selected=fs::u8path(std::string(selected->string())),frame,layers,budget,offset,overlap,headroom,continuity,previewOnly,maxSeconds,speeds,previewPath]() mutable {
                try{
                    System sys;if(FMOD::System_Create(&sys.p)!=FMOD_OK||!sys.p||sys.p->setOutput(FMOD_OUTPUTTYPE_NOSOUND_NRT)!=FMOD_OK||sys.p->init(32,FMOD_INIT_NORMAL,nullptr)!=FMOD_OK)throw std::runtime_error("Cannot initialise audio decoder.");
                    auto target=decode(sys.p,selected,maxSeconds>0?maxSeconds:601);if(target.empty())throw std::runtime_error("Unsupported audio codec. Convert the file to WAV.");if(target.size()>600*sfx::rate)throw std::runtime_error("Maximum import duration is 10 minutes.");
                    std::vector<sfx::Atom> bank;int decoded=0;for(auto const& [id,p]:files){auto audio=decode(sys.p,p,120);if(!audio.empty()){++decoded;sfx::addAtoms(bank,id,audio,frame,overlap,speeds);}}
                    if(bank.empty())throw std::runtime_error("Could not decode any SFX in the library.");
                    auto result=sfx::match(target,bank,frame,layers,budget,overlap,headroom,continuity);if(result.capped)throw std::runtime_error("Trigger budget exceeded. Set Trigger limit to 0 (unlimited) or increase it; no objects were inserted.");
                    std::map<int,std::vector<size_t>> bySound;for(size_t i=0;i<result.events.size();++i)bySound[result.events[i].id].push_back(i);
                    std::vector<float> mix(target.size(),0.f);
                    for(auto const& [id,indices]:bySound){auto it=files.find(id);if(it==files.end())continue;auto audio=decode(sys.p,it->second,120);for(auto index:indices)sfx::renderEvent(mix,audio,result.events[index]);}
                    double energy=0,err=0;for(size_t i=0;i<target.size();++i){energy+=double(target[i])*target[i];double d=double(target[i])-mix[i];err+=d*d;}
                    double waveformFit=energy>0?100*std::clamp(1-err/energy,0.,1.):0.;
                    writePreview(previewPath,mix);
                    geode::queueInMainThread([serial,result=std::move(result),decoded,offset,previewOnly,previewPath,waveformFit]() mutable {
                        busy=false;auto ui=EditorUI::get();if(!ui||serial!=editorSerial)return;
                        auto layer=ui->m_editorLayer;if(!layer||layer->m_isPlatformer)return;
                        if(result.events.empty()){notice("No audible matching segments found.");return;}
                        if(previewOnly){notice(fmt::format("Preview saved: {}. {} SFX events, {} effects. Waveform error score: {:.1f}%. Disable Preview only and set Preview length to 0 to generate full triggers.",utf8(previewPath),result.events.size(),decoded,waveformFit));return;}
                        std::string objects;objects.reserve(60000);size_t count=0;size_t batch=0;auto flush=[&]{if(objects.empty())return;auto inserted=layer->createObjectsFromString(objects.c_str(),false,false);if(inserted)count+=inserted->count();objects.clear();batch=0;};
                        for(auto const& e:result.events){auto p=layer->posForTime(float(offset+e.timeMs/1000.));objects+=fmt::format("1,3602,2,{:.3f},3,{:.3f},392,{},404,{},406,{:.5f},408,{},410,{},409,{},411,{},433,1;",p.x,150.f+30.f*e.lane,e.id,e.pitch,e.gain,e.startMs,e.endMs,e.fadeIn,e.fadeOut);if(++batch>=500)flush();}
                        flush();layer->dirtifyTriggers();
                        notice(fmt::format("Inserted {} SFX triggers. Analysed {} local effects. Waveform error score: {:.1f}% (not perceptual similarity). Preview WAV: {}",count,decoded,waveformFit,utf8(previewPath)));
                    });
                }catch(std::exception const& e){std::string message=e.what();geode::queueInMainThread([serial,message]{busy=false;if(EditorUI::get()&&serial==editorSerial)notice(message);});}
            }).detach();
        });
    }
};
