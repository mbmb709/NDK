#include "../src/matcher.hpp"
#include <cassert>
#include <cmath>
#include <numbers>
int main(){
 std::vector<float> a(sfx::rate);
 for(size_t i=0;i<a.size();++i)a[i]=.4f*std::sin(2*std::numbers::pi_v<float>*440*i/sfx::rate);
 std::vector<sfx::Atom> bank;sfx::addAtoms(bank,1,a,80);
 auto r=sfx::match(a,bank,80,4,0,18,.72f,.18f);
 assert(!r.events.empty()&&!r.capped);
 for(auto &e:r.events){assert(e.fadeIn>=0&&e.fadeIn<=18);assert(e.fadeIn+e.fadeOut<=e.endMs-e.startMs);assert(e.gain>=0&&e.gain<=.72001f);}
 int maxTime=0;for(auto&e:r.events)if(e.timeMs>maxTime)maxTime=e.timeMs;assert(maxTime>850);
 auto z=sfx::match(a,bank,80,4,1,18,.72f,.18f);assert(z.capped);
}
