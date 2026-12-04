#include "core.h"
#include <iostream>
#include <stdexcept>
#include <cmath>
#include <limits>
void require(bool ok,const char* msg) {if(!ok) throw std::runtime_error(msg);}
int main() {
 try {
 ion::Settings s; s.device=oidn::DeviceType::CPU; s.threads=2;
 std::vector<float> image(32*32*3,.5f),a(image.size(),.7f),n(image.size(),0.f);
 for(size_t i=2;i<n.size();i+=3)n[i]=1;
 int checks=0;
 for(auto q:{ion::Quality::Fast,ion::Quality::Balanced,ion::Quality::High}) {
  s.quality=q; auto out=ion::denoise(32,32,image,{}, {},s);
  require(out.size()==image.size(),"size");
  for(auto v:out)require(std::isfinite(v)&&std::abs(v-.5f)<.15f,"constant preservation"); ++checks;
 }
 std::vector<float> noisy=image;
 for(size_t i=0;i<noisy.size();++i)noisy[i]+=(int((i*1664525u+1013904223u)%1000)-500)*.0004f;
 auto smooth=ion::denoise(32,32,noisy,{}, {},s);
 double before=0,after=0;
 for(size_t i=0;i<noisy.size();++i){before+=std::pow(noisy[i]-.5f,2);after+=std::pow(smooth[i]-.5f,2);}
 require(after<before,"noise reduction"); ++checks;
 s.mix=.5f; auto blended=ion::denoise(32,32,noisy,{}, {},s);
 for(size_t i=0;i<noisy.size();++i)require(std::abs(blended[i]-(noisy[i]+smooth[i])*.5f)<1e-5f,"mix blend"); ++checks;
 s.mix=1;
 auto out=ion::denoise(32,32,image,a,n,s); require(out.size()==image.size(),"guided"); ++checks;
 s.mix=0; require(ion::denoise(32,32,image,{}, {},s)==image,"mix bypass"); ++checks;
 s.mix=1; s.residual=true; out=ion::denoise(32,32,image,{}, {},s);
 for(float v:out)require(std::abs(v)<.15f,"residual"); ++checks;
 auto rejects=[&](auto fn) { bool caught=false; try{fn();}catch(const std::exception&){caught=true;} require(caught,"expected rejection");++checks;};
 rejects([&]{ion::denoise(0,32,image,{}, {},s);});
 rejects([&]{ion::denoise(32,32,image,{},n,s);});
 rejects([&]{ion::denoise(32,32,image,a,{1},s);});
 rejects([&]{ion::denoise(32,32,image,{}, {},s,[]{return true;});});
 image[0]=std::numeric_limits<float>::quiet_NaN();
 rejects([&]{ion::denoise(32,32,image,{}, {},s);});
 std::cout<<checks<<" scenarios passed\n";
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
