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
 {
  ion::TemporalSettings ts; ts.radius=1; ts.strength=1.f; ts.threshold=0.15f; ts.searchRadius=2;
  std::vector<float> f0(32*32*3,.5f),f1(32*32*3,.5f),f2(32*32*3,.5f);
  for(size_t i=0;i<f0.size();++i) {
   f0[i]+=((i%3)==0?0.06f:-0.03f);
   f1[i]+=((i%3)==1?0.06f:-0.03f);
   f2[i]+=((i%3)==2?0.06f:-0.03f);
  }
  auto tOut=ion::temporalStabilize(32,32,{&f0,&f1,&f2},1,ts);
  double tBefore=0,tAfter=0;
  for(size_t i=0;i<f1.size();++i){tBefore+=std::pow(f1[i]-.5f,2);tAfter+=std::pow(tOut[i]-.5f,2);}
  require(tAfter<tBefore*0.3,"temporal noise reduction"); ++checks;
  // Moving bright object should not ghost onto background.
  std::vector<float> m0(32*32*3,.1f),m1(32*32*3,.1f),m2(32*32*3,.1f);
  for(int y=12;y<16;++y)for(int x=4;x<8;++x)for(int c=0;c<3;++c)m0[(y*32+x)*3+c]=5.f;
  for(int y=12;y<16;++y)for(int x=16;x<20;++x)for(int c=0;c<3;++c)m1[(y*32+x)*3+c]=5.f;
  for(int y=12;y<16;++y)for(int x=24;x<28;++x)for(int c=0;c<3;++c)m2[(y*32+x)*3+c]=5.f;
  auto mOut=ion::temporalStabilize(32,32,{&m0,&m1,&m2},1,ts);
  require(std::abs(mOut[(14*32+6)*3]-0.1f)<0.05f,"temporal anti-ghosting"); ++checks;
  ts.radius=0;
  require(ion::temporalStabilize(32,32,{&f0,&f1,&f2},1,ts)==f1,"temporal radius=0 bypass"); ++checks;
  ts.radius=1;
  rejects([&]{ion::temporalStabilize(32,32,{&f0,&f1,&f2},1,ts,[]{return true;});});
  // 9-frame multi-threaded temporal stabilization (radius=4, 64x64)
  {
   ion::TemporalSettings ts4{4,1.0f,0.15f,2};
   std::vector<std::vector<float>> seq(9,std::vector<float>(64*64*3,0.4f));
   for(int f=0;f<9;++f)
    for(size_t i=0;i<seq[f].size();++i)
     seq[f][i]+=(((i+size_t(f))%3)==0?0.06f:-0.03f);
   std::vector<const std::vector<float>*> ptrs;
   for(const auto& b : seq) ptrs.push_back(&b);
   auto out9=ion::temporalStabilize(64,64,ptrs,4,ts4);
   double b9=0,a9=0;
   for(size_t i=0;i<seq[4].size();++i){b9+=std::pow(seq[4][i]-0.4f,2);a9+=std::pow(out9[i]-0.4f,2);}
   require(a9<b9*0.1,"9-frame multithreaded temporal stabilization"); ++checks;
  }
  // Highlight firefly clamping: isolated single-frame spike on static background.
  {
   ion::TemporalSettings tsf{1,1.0f,0.25f,2};
   std::vector<float> s0(32*32*3,0.2f),s1(32*32*3,0.2f),s2(32*32*3,0.2f);
   for(int c=0;c<3;++c) s1[(16*32+16)*3+c]=25.0f;
   auto fout=ion::temporalStabilize(32,32,{&s0,&s1,&s2},1,tsf);
   require(fout[(16*32+16)*3]<0.5f,"highlight firefly clamping"); ++checks;
  }
  // Sub-pixel alignment: half-pixel shifted edge across frames.
  {
   ion::TemporalSettings tss{1,1.0f,0.15f,2};
   std::vector<float> e0(32*32*3,0.1f),e1(32*32*3,0.1f),e2(32*32*3,0.1f);
   auto fillEdge=[](std::vector<float>& b, float cx) {
    for(int y=0;y<32;++y) for(int x=0;x<32;++x) {
     float v=std::clamp(float(x)-cx,0.f,1.f)*0.8f+0.1f;
     for(int c=0;c<3;++c) b[(y*32+x)*3+c]=v;
    }
   };
   fillEdge(e0,15.0f); fillEdge(e1,15.5f); fillEdge(e2,16.0f);
   auto eout=ion::temporalStabilize(32,32,{&e0,&e1,&e2},1,tss);
   require(std::abs(eout[(16*32+16)*3]-e1[(16*32+16)*3])<0.08f,"sub-pixel edge alignment"); ++checks;
  }
 }
 std::cout<<checks<<" scenarios passed\n";
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
