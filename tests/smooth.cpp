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
 auto z=sfx::match(a,bank,80,4,1,18,.9f,.18f);assert(z.capped);
}
