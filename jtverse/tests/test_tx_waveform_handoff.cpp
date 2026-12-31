// JTverse alpha11 offline tests: waterfall markers and mid-TX waveform handoff.
#include "jtverse/src/TxWaveformHandoff.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <thread>

static int passed=0, failed=0;
static void check(bool ok, char const* name)
{
  if(ok) ++passed; else ++failed;
  std::printf("%s %s\n",ok?"[PASS]":"[FAIL]",name);
}

extern "C" {
void genft8_(char*,int*,int*,char*,char*,int*,int,int) {}
void genft4_(char*,int*,char*,char*,int*,int,int) {}
void gen_ft8wave_(int*,int*,int*,float*,float*,float* f0,float*,float* wave,int*,int* n)
{
  for(int i=0;i<*n;++i) wave[i]=float(std::sin(2.0*M_PI*double(*f0)*i/48000.0));
}
void gen_ft4wave_(int*,int*,int*,float*,float* f0,float*,float* wave,int*,int* n)
{
  for(int i=0;i<*n;++i) wave[i]=float(std::sin(2.0*M_PI*double(*f0)*i/48000.0));
}
}

using namespace omnijt;

static QsoSlot slot(int i,std::string const& msg)
{
  QsoSlot s;
  s.index=i;
  if(!msg.empty()){s.step=QsoStep::Report;s.nextTxMessage=msg;}
  return s;
}

static std::vector<float> tone(double f, double amp, int n)
{
  std::vector<float> v(n);
  for(int i=0;i<n;++i)v[i]=float(amp*std::sin(2.0*M_PI*f*i/48000.0));
  return v;
}

int main()
{
  std::vector<QsoSlot> slots={slot(0,""),slot(1,"W1AW K5PO -10"),slot(2,"K1ABC K5PO RR73")};
  std::vector<std::string> msgs={"W1AW K5PO -10","K1ABC K5PO RR73"};
  auto ids=markerSlotsFor(msgs,slots);
  check(ids==std::vector<int>({2,3}),"labels keep slot numbers when slot 1 is empty");

  for(TxMode mode:{TxMode::FT8,TxMode::FT4})
  for(bool split:{false,true})
  for(int n:{2,3})
  {
    std::vector<std::string> m={"A K5PO -10","B K5PO -11","C K5PO -12"};
    m.resize(n);
    bool ok=true;
    for(int f:{300,900,1499,1500,1800,1999,2000,2200,2700,2900})
    {
      int xit=MultiStreamTx::computePendingXit(f,split,false,false,false,mode==TxMode::FT4?"FT4":"FT8");
      auto a=clusterForTxFreq(m,f,xit,mode);
      auto expected=MultiStreamTx::defaultClusterOffsets(f-xit,n,mode);
      for(auto& s:a)s.freqHz+=xit;
      auto mk=makeTxMarkers(n,a,n==2?std::vector<int>{2,3}:std::vector<int>{1,2,3});
      ok=ok && int(mk.size())==n;
      for(int i=0;i<int(mk.size());++i)
        ok=ok && std::abs(mk[i].freqHz-(expected[i]+xit))<1e-9;
    }
    char name[160];
    std::snprintf(name,sizeof name,"%s %s: %d markers at generated frequencies, including downshift",
      mode==TxMode::FT4?"FT4":"FT8",split?"Fake It":"Split None",n);
    check(ok,name);
  }

  {
    auto a=clusterForTxFreq({"A","B","C"},2900,0,TxMode::FT8);
    auto mk=makeTxMarkers(3,a,{1,2,3});
    check(mk.size()==3 && mk[0].freqHz==2580 && mk[1].freqHz==2640 && mk[2].freqHz==2700,
          "Split None at 2900 Hz shows the cluster shifted down to 2580/2640/2700 (upper edge 2750 Hz)");
    check(makeTxMarkers(1,a,{1,2,3}).empty(),"Max QSOs 1 uses the stock bracket");
    std::vector<StreamSpec> one={StreamSpec("CQ K5PO EM26",900)};
    check(makeTxMarkers(3,one,{1}).empty(),"single stream uses the stock bracket");
    check(makeTxMarkers(3,{},{}).empty(),"no streams uses the stock bracket");
    std::vector<StreamSpec> four(4);
    check(makeTxMarkers(3,four,{1,2,3}).empty(),"no markers for more than 3 streams");
  }

  for(int n:{2,3})
  {
    MultiStreamTxConfig cfg;
    cfg.maxQsos=n;
    cfg.txUnlockSetting=true;
    std::vector<std::string> m={"W1AW K5PO -10","K1ABC K5PO -11","N0CALL K5PO -12"};
    m.resize(n);
    int const f=2200;
    int const xit=MultiStreamTx::computePendingXit(f,true,false,false,false,"FT8");
    auto r=MultiStreamTx::generate(clusterForTxFreq(m,f,xit,TxMode::FT8),cfg);
    TxGateState gate;
    bool const safe=gate.checkBufferAndLatchClip(r);
    double const want=-20.0*std::log10(double(n));
    char name[160];
    std::snprintf(name,sizeof name,"%d-stream rebuilt waveform keeps %.2f dB per stream and no clipping",n,want);
    check(safe && r.numStreams==n && std::abs(r.perStreamPowerRelSingleDb-want)<0.01
          && r.freqsHz[0]==f-xit && r.clippedSamples==0,name);

    if(n==3)
    {
      auto bad=clusterForTxFreq(m,4990,0,TxMode::FT8);
      // Above the ceiling the cluster is shifted down, so it remains valid.
      check(!bad.empty() && bad.back().freqHz<=2750.0,"high requested frequency is kept inside the passband");
    }
  }

  int const N=12000;
  auto oldWave=tone(1500,0.4,N);
  {
    MultiTxHandoff h;
    MultiTxPlayer p(h);
    h.beginPeriod();
    p.start(48000,true);
    std::vector<float> out;
    for(int i=0;i<1000;++i)out.push_back(p.sample(i,oldWave[i]));
    bool same=true;
    for(int i=0;i<1000;++i)same=same&&out[i]==oldWave[i];
    check(same,"without a frequency change playback is unchanged");

    auto nw=tone(1800,0.4,N);
    auto copy=nw;
    bool wait=h.publish(std::move(copy),false);
    check(!wait,"same rig offset doesn't need to hold the handoff");
    for(int i=1000;i<3000;++i)out.push_back(p.sample(i,oldWave[i]));
    bool after=true;
    for(int i=2000;i<3000;++i)after=after&&out[i]==nw[i];
    check(after,"audio switches to the replacement buffer at the same sample position");
    double step=0;
    for(std::size_t i=1;i<out.size();++i)step=std::max(step,double(std::abs(out[i]-out[i-1])));
    check(step<0.11,"transition has no discontinuous sample jump");
    double pk=0;
    for(float v:out)pk=std::max(pk,double(std::abs(v)));
    check(pk<=0.40001,"transition doesn't increase peak level");
  }
  {
    MultiTxHandoff h;
    MultiTxPlayer p(h);
    h.beginPeriod();
    p.start(48000,true);
    int i=0;
    for(;i<100;++i)p.sample(i,oldWave[i]);
    bool wait=h.publish(tone(1700,0.3,N),true);
    check(wait && !h.isSilentForRig(),"rig-offset change waits for the audio fade-out");
    for(int k=0;k<480;++k,++i)p.sample(i,oldWave[i]);
    bool silent=h.isSilentForRig();
    bool held=true;
    for(int k=0;k<200;++k,++i)held=(p.sample(i,oldWave[i])==0.0f)&&held;
    check(silent&&held,"audio stays silent until the GUI applies the new rig offset");

    auto latest=tone(1900,0.3,N);
    auto c=latest;
    h.publish(std::move(c),true);
    h.releaseRigHold();
    std::vector<float> out;
    int start=i;
    for(;i<4000;++i)out.push_back(p.sample(i,oldWave[i]));
    bool ok=true;
    for(int k=3000;k<4000;++k)ok=ok&&out[k-start]==latest[k];
    check(ok,"after the rig changes, the latest replacement fades in");
  }
  {
    MultiTxHandoff h;
    MultiTxPlayer p(h);
    h.beginPeriod();
    auto nw=tone(1600,0.3,N);
    auto c=nw;
    bool wait=h.publish(std::move(c),true);
    h.releaseRigHold();
    p.start(48000,true);
    check(!wait && p.sample(10,oldWave[10])==nw[10],"change before audio starts plays the replacement from the start");
    p.stop();

    h.beginPeriod();
    p.start(48000,true);
    check(p.sample(10,oldWave[10])==oldWave[10],"next transmission starts from its original buffer");
    h.publish(tone(1600,0.3,N),true);
    h.endPeriod();
    p.stop();
    p.start(48000,false);
    check(p.sample(10,oldWave[10])==oldWave[10],"stock playback ignores replacement buffers");
  }
  {
    MultiTxHandoff h;
    MultiTxPlayer p(h);
    h.beginPeriod();
    p.start(48000,true);
    auto a=std::vector<float>(N,0.1f);
    std::atomic<bool> done{false};
    std::atomic<bool> bad{false};
    std::thread writer([&]{
      for(int k=0;k<200;++k)
      {
        h.publish(std::vector<float>(N,0.1f+0.001f*(k%10)),false);
        std::this_thread::yield();
      }
      done=true;
    });
    int i=0;
    while(!done || i<N)
    {
      int idx=i%N;
      float v=p.sample(idx,0.1f);
      if(!std::isfinite(v)||v< -1e-6f||v>0.12f)bad=true;
      ++i;
      if(done && i>=N)break;
    }
    writer.join();
    check(!bad,"concurrent GUI publications and audio reads stay within bounds");
  }

  std::printf("alpha11 tests: %d passed, %d failed\n",passed,failed);
  return failed?1:0;
}
