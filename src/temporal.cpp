#include "temporal.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <thread>
namespace ion {
std::vector<float> temporalStabilize(int w, int h,
 const std::vector<const std::vector<float>*>& frames, int centerIndex,
 const TemporalSettings& ts, std::function<bool()> cancelled) {
  if(w<=0 || h<=0 || size_t(w)>std::numeric_limits<size_t>::max()/size_t(h)/3)
    throw std::invalid_argument("Invalid image dimensions");
  if(centerIndex<0 || size_t(centerIndex)>=frames.size() || !frames[centerIndex])
    throw std::invalid_argument("Invalid center frame");
  const size_t count=size_t(w)*size_t(h)*3;
  if(frames[centerIndex]->size()!=count)
    throw std::invalid_argument("Center frame has mismatched RGB dimensions");
  if(ts.radius<0 || ts.strength<0.f || ts.strength>1.f || !std::isfinite(ts.strength) ||
     ts.threshold<0.f || !std::isfinite(ts.threshold) || ts.searchRadius<0)
    throw std::invalid_argument("Invalid temporal settings");
  if(cancelled && cancelled()) throw std::runtime_error("Denoising cancelled");
  const auto& center=*frames[centerIndex];
  if(ts.radius==0 || ts.strength==0.f || frames.size()<=1) return center;

  std::vector<const std::vector<float>*> neighbors;
  for(size_t f=0;f<frames.size();++f) {
    if(int(f)==centerIndex || !frames[f] || frames[f]->size()!=count) continue;
    neighbors.push_back(frames[f]);
  }
  if(neighbors.empty()) return center;

  auto tonemap=[](float v) {
    if(!std::isfinite(v)) return 0.f;
    return v/(1.f+std::fabs(v));
  };
  std::vector<float> centerTm(count);
  for(size_t i=0;i<count;++i) centerTm[i]=tonemap(center[i]);
  std::vector<std::vector<float>> neighborTm(neighbors.size(),std::vector<float>(count));
  for(size_t f=0;f<neighbors.size();++f)
    for(size_t i=0;i<count;++i) neighborTm[f][i]=tonemap((*neighbors[f])[i]);

  const int sr=std::min(ts.searchRadius,4);
  const float hParam=std::max(ts.threshold,1e-4f);
  const float invH2=1.f/(hParam*hParam);
  const float cutoff=4.f*hParam*hParam;
  const float fastStaticCutoff=0.05f*hParam*hParam;

  std::vector<float> result(count);
  std::atomic<bool> wasCancelled{false};

  auto sampleBilinear=[&](const std::vector<float>& buf, float fx, float fy, int c) -> float {
    const float cx=std::clamp(fx,0.f,float(w-1));
    const float cy=std::clamp(fy,0.f,float(h-1));
    const int x0=int(std::floor(cx)),y0=int(std::floor(cy));
    const int x1=std::min(x0+1,w-1),y1=std::min(y0+1,h-1);
    const float tx=cx-float(x0),ty=cy-float(y0);
    const float v00=buf[(size_t(y0)*w+x0)*3+c];
    const float v10=buf[(size_t(y0)*w+x1)*3+c];
    const float v01=buf[(size_t(y1)*w+x0)*3+c];
    const float v11=buf[(size_t(y1)*w+x1)*3+c];
    return (v00*(1.f-tx)+v10*tx)*(1.f-ty)+(v01*(1.f-tx)+v11*tx)*ty;
  };

  auto patchMse=[&](size_t f, int x, int y, int nx, int ny) -> float {
    float ssd=0.f;
    int samples=0;
    for(int py=-1;py<=1;++py) {
      const int cy=y+py,qy=ny+py;
      if(cy<0||cy>=h||qy<0||qy>=h) continue;
      for(int px=-1;px<=1;++px) {
        const int cx=x+px,qx=nx+px;
        if(cx<0||cx>=w||qx<0||qx>=w) continue;
        const size_t ci=(size_t(cy)*w+cx)*3,qi=(size_t(qy)*w+qx)*3;
        for(int c=0;c<3;++c) {
          const float d=centerTm[ci+c]-neighborTm[f][qi+c];
          ssd+=d*d;
        }
        ++samples;
      }
    }
    return samples>0 ? ssd/float(samples*3) : 0.f;
  };

  auto patchMseSub=[&](size_t f, int x, int y, float fx, float fy) -> float {
    float ssd=0.f;
    int samples=0;
    for(int py=-1;py<=1;++py) {
      const int cy=y+py;
      const float qy=fy+float(py);
      if(cy<0||cy>=h||qy<0.f||qy>float(h-1)) continue;
      for(int px=-1;px<=1;++px) {
        const int cx=x+px;
        const float qx=fx+float(px);
        if(cx<0||cx>=w||qx<0.f||qx>float(w-1)) continue;
        const size_t ci=(size_t(cy)*w+cx)*3;
        for(int c=0;c<3;++c) {
          const float d=centerTm[ci+c]-sampleBilinear(neighborTm[f],qx,qy,c);
          ssd+=d*d;
        }
        ++samples;
      }
    }
    return samples>0 ? ssd/float(samples*3) : 0.f;
  };

  auto processRows=[&](int yStart, int yEnd) {
    for(int y=yStart;y<yEnd;++y) {
      if(wasCancelled.load(std::memory_order_relaxed)) return;
      if(cancelled && cancelled()) { wasCancelled.store(true,std::memory_order_relaxed); return; }
      for(int x=0;x<w;++x) {
        const size_t cIdx=(size_t(y)*w+x)*3;
        float sum[3]={center[cIdx],center[cIdx+1],center[cIdx+2]};
        float wSum=1.f;
        float nbMin[3]={std::numeric_limits<float>::max(),std::numeric_limits<float>::max(),std::numeric_limits<float>::max()};
        float nbMax[3]={-std::numeric_limits<float>::max(),-std::numeric_limits<float>::max(),-std::numeric_limits<float>::max()};
        int validMatches=0;
        for(size_t f=0;f<neighbors.size();++f) {
          int bestX=x,bestY=y;
          float bestDist=patchMse(f,x,y,x,y);
          if(bestDist>fastStaticCutoff && sr>0) {
            for(int dy=-sr;dy<=sr;++dy) {
              const int ny=std::clamp(y+dy,0,h-1);
              for(int dx=-sr;dx<=sr;++dx) {
                if(dx==0 && dy==0) continue;
                const int nx=std::clamp(x+dx,0,w-1);
                const float mse=patchMse(f,x,y,nx,ny);
                if(mse<bestDist) { bestDist=mse; bestX=nx; bestY=ny; }
              }
            }
          }
          // Half-pixel sub-pixel refinement when motion/aliasing offset is present.
          float subX=float(bestX),subY=float(bestY);
          if(bestDist>fastStaticCutoff && sr>0) {
            for(int sy=-1;sy<=1;++sy) {
              for(int sx=-1;sx<=1;++sx) {
                if(sx==0 && sy==0) continue;
                const float fx=std::clamp(float(bestX)+0.5f*float(sx),0.f,float(w-1));
                const float fy=std::clamp(float(bestY)+0.5f*float(sy),0.f,float(h-1));
                const float mse=patchMseSub(f,x,y,fx,fy);
                if(mse<bestDist) { bestDist=mse; subX=fx; subY=fy; }
              }
            }
          }
          if(bestDist<=cutoff) {
            const float wgt=std::exp(-bestDist*invH2);
            const bool isInt=(subX==float(bestX) && subY==float(bestY));
            const size_t nIdx=(size_t(bestY)*w+bestX)*3;
            for(int c=0;c<3;++c) {
              const float nv=isInt ? (*neighbors[f])[nIdx+c] : sampleBilinear(*neighbors[f],subX,subY,c);
              sum[c]+=wgt*nv;
              nbMin[c]=std::min(nbMin[c],nv);
              nbMax[c]=std::max(nbMax[c],nv);
            }
            wSum+=wgt;
            ++validMatches;
          }
        }
        // Highlight firefly clamping: when >=2 temporal neighbors track the region,
        // clamp isolated single-frame spikes to the temporal neighbor envelope.
        for(int c=0;c<3;++c) {
          float centerVal=center[cIdx+c];
          if(validMatches>=2) {
            const float margin=std::max(1e-4f,ts.threshold*0.25f*(1.f+std::fabs(nbMax[c])));
            const float lo=nbMin[c]-margin;
            const float hi=nbMax[c]+margin;
            if(centerVal>hi || centerVal<lo) {
              const float clamped=std::clamp(centerVal,lo,hi);
              centerVal=centerVal+ts.strength*(clamped-centerVal);
              sum[c]+=(centerVal-center[cIdx+c]);
            }
          }
          const float avg=sum[c]/wSum;
          result[cIdx+c]=centerVal+ts.strength*(avg-centerVal);
        }
      }
    }
  };

  const unsigned hw=std::thread::hardware_concurrency();
  const int numThreads=(h>=64 && hw>1) ? std::min<int>(int(hw),h/16) : 1;
  if(numThreads<=1) {
    processRows(0,h);
  } else {
    std::vector<std::thread> workers;
    workers.reserve(numThreads);
    const int chunk=(h+numThreads-1)/numThreads;
    for(int t=0;t<numThreads;++t) {
      const int y0=t*chunk,y1=std::min(h,y0+chunk);
      if(y0<y1) workers.emplace_back(processRows,y0,y1);
    }
    for(auto& th : workers) th.join();
  }
  if(wasCancelled.load(std::memory_order_relaxed)) throw std::runtime_error("Denoising cancelled");
  return result;
}
}
