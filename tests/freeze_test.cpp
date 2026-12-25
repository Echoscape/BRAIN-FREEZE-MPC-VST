#include "FreezeEngine.h"
#include <cstdio>
int main(){
  const double sr=44100, bpm=120; const int N=(int)(sr*5);
  std::vector<float> L(N),R(N);
  for(int i=0;i<N;i++){ double t=i/sr; float v = t<1.0 ? (float)(0.3*std::sin(2*M_PI*220*t)+0.2*std::sin(2*M_PI*330*t)+0.1*std::sin(2*M_PI*440*t)) : 0.f; L[i]=v; R[i]=v; }
  auto rms=[&](const std::vector<float>& x,double a,double b){double e=0;int n=0;for(int i=(int)(a*sr);i<(int)(b*sr);i++){e+=x[i]*x[i];n++;}return 10*log10(e/n+1e-20);};
  for (int trig : {0,1}) for (int fx : {0,1}) {
    bf::Engine e; e.prepare(sr); bf::Settings s; s.trigger=trig; s.buffers=1; s.gapBeats=1.0; s.rotateBeats=4;
    if (fx){ s.crystal=0.6f; s.robot=0.5f; s.shiftHz=150; s.filter=bf::FLP4; s.cutoff=1500; s.reso=0.4f; s.width=1; }
    std::vector<float> oL(N,0),oR(N,0); double ppq=0, bps=bpm/60/sr;
    for(int i=0;i<N;i+=128){ int n=std::min(128,N-i); s.hold = (i/sr)>0.5; if(trig==0) s.gapBeats = (i/sr)<0.9 ? 1.0 : 1000.0; // auto: stop recapturing after input ends
      e.process(&L[i],&R[i],&oL[i],&oR[i],n,ppq,bps,s,true); ppq+=n*bps; }
    bool finite=true; float pk=0; for(int i=0;i<N;i++){ if(!std::isfinite(oL[i])||!std::isfinite(oR[i])) finite=false; pk=std::max(pk,std::fabs(oL[i])); }
    double corr=0,eL=0,eR=0; for(int i=(int)(2*sr);i<N;i++){corr+=oL[i]*oR[i]; eL+=oL[i]*oL[i]; eR+=oR[i]*oR[i];}
    printf("%s%s: input %.1f dB | frozen 2-3s %.1f dB, 4-5s %.1f dB | peak %.2f | L/R corr %.2f | %s\n", trig?"Hold":"Auto", fx?"+FX":"   ",
      rms(L,0.2,0.9), rms(oL,2,3), rms(oL,4,5), pk, corr/std::sqrt(eL*eR+1e-20), finite?"finite":"NaN!");
  }
}
