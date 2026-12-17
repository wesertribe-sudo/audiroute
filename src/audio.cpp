#include "audio.h"
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <ksmedia.h>
#include <functiondiscoverykeys_devpkey.h>
#include <propvarutil.h>
#include <atomic>
#include <thread>
#include <algorithm>
#include <sstream>
#include <memory>
#include <cmath>
#include <new>
#include <utility>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <array>
#include <iomanip>

template<class T> struct Ptr {
 T* p=nullptr; Ptr()=default; ~Ptr(){ if(p)p->Release(); } Ptr(const Ptr&)=delete; Ptr& operator=(const Ptr&)=delete;
 T** put(){ if(p){p->Release();p=nullptr;} return &p;} T* operator->()const{return p;} operator T*()const{return p;} T** operator&(){return put();}
};
namespace {
constexpr int rates[]={8000,11025,16000,22050,32000,44100,48000,88200,96000,176400,192000};
constexpr size_t kTaps=64,kPhases=256,kCenter=kTaps/2;
constexpr EqBandSettings kEqDefaults[EQ_BAND_COUNT]={{60.0f,0.0f,1.0f},{150.0f,0.0f,1.0f},{400.0f,0.0f,1.0f},{1000.0f,0.0f,1.0f},{2500.0f,0.0f,1.0f},{6000.0f,0.0f,1.0f},{12000.0f,0.0f,1.0f}};
struct AtomicEqBand {std::atomic<float> frequency{1000.0f},gain{0.0f},q{1.0f};};
std::array<AtomicEqBand,EQ_BAND_COUNT> gEqBands{};
struct EqDefaultsInit {EqDefaultsInit(){for(int i=0;i<EQ_BAND_COUNT;i++){gEqBands[i].frequency=kEqDefaults[i].frequency;gEqBands[i].gain=kEqDefaults[i].gainDb;gEqBands[i].q=kEqDefaults[i].q;}}} gEqDefaultsInit;
std::atomic<bool> gEqPlayback{false},gEqRecording{false};
constexpr LimiterSettings kLimiterDefaults{0.0f,-6.0f,-1.0f,1.0f,100.0f,3.0f,3.0f,0.0f,20.0f};
struct AtomicLimiterSettings {std::atomic<float> inputDb{0},thresholdDb{-6},ceilingDb{-1},attackMs{1},releaseMs{100},lookaheadMs{3},kneeDb{3},outputDb{0},ratio{20};};
AtomicLimiterSettings gLimiterSettings;
struct LimiterDefaultsInit {LimiterDefaultsInit(){gLimiterSettings.inputDb=kLimiterDefaults.inputDb;gLimiterSettings.thresholdDb=kLimiterDefaults.thresholdDb;gLimiterSettings.ceilingDb=kLimiterDefaults.ceilingDb;gLimiterSettings.attackMs=kLimiterDefaults.attackMs;gLimiterSettings.releaseMs=kLimiterDefaults.releaseMs;gLimiterSettings.lookaheadMs=kLimiterDefaults.lookaheadMs;gLimiterSettings.kneeDb=kLimiterDefaults.kneeDb;gLimiterSettings.outputDb=kLimiterDefaults.outputDb;gLimiterSettings.ratio=kLimiterDefaults.ratio;}} gLimiterDefaultsInit;
std::atomic<bool> gLimiterPlayback{false},gLimiterRecording{false};
std::atomic<float> gLimiterPlaybackReduction{0},gLimiterRecordingReduction{0};
std::atomic<float> gInputPeakL{-120},gInputPeakR{-120},gInputRmsL{-120},gInputRmsR{-120};
std::atomic<float> gOutputPeakL{-120},gOutputPeakR{-120},gOutputRmsL{-120},gOutputRmsR{-120};
float ToDbfs(double value){return value>1.0e-6?std::max(-120.0f,(float)(20.0*std::log10(value))):-120.0f;}
struct Biquad {float b0=1,b1=0,b2=0,a1=0,a2=0;};
Biquad MakePeak(float frequency,float gainDb,float q,int rate){
 constexpr double pi=3.14159265358979323846;double f=std::clamp((double)frequency,10.0,std::max(10.0,(double)rate*0.45));double Q=std::clamp((double)q,0.3,10.0);double A=std::pow(10.0,(double)gainDb/40.0),w=2*pi*f/rate,alpha=std::sin(w)/(2*Q),c=std::cos(w);double a0=1+alpha/A;
 Biquad b;b.b0=(float)((1+alpha*A)/a0);b.b1=(float)((-2*c)/a0);b.b2=(float)((1-alpha*A)/a0);b.a1=(float)((-2*c)/a0);b.a2=(float)((1-alpha/A)/a0);return b;
}
struct EqProcessor {
 EqBandSettings smooth[EQ_BAND_COUNT]{};Biquad coeff[EQ_BAND_COUNT]{};float z1[EQ_BAND_COUNT][2]{},z2[EQ_BAND_COUNT][2]{};bool initialized=false;float wet=0,wetStep=0.001f;
 void Update(int rate,UINT32 frames){double alpha=1.0-std::exp(-(double)frames/std::max(1.0,rate*0.1));wetStep=(float)(1.0-std::exp(-1.0/std::max(1.0,rate*0.02)));for(int i=0;i<EQ_BAND_COUNT;i++){EqBandSettings target{gEqBands[i].frequency.load(std::memory_order_relaxed),gEqBands[i].gain.load(std::memory_order_relaxed),gEqBands[i].q.load(std::memory_order_relaxed)};if(!initialized)smooth[i]=target;else{smooth[i].frequency=(float)std::exp(std::log(std::max(10.0f,smooth[i].frequency))+alpha*(std::log(std::max(10.0f,target.frequency))-std::log(std::max(10.0f,smooth[i].frequency))));smooth[i].gainDb+=(float)alpha*(target.gainDb-smooth[i].gainDb);smooth[i].q=(float)std::exp(std::log(std::max(0.3f,smooth[i].q))+alpha*(std::log(std::max(0.3f,target.q))-std::log(std::max(0.3f,smooth[i].q))));}coeff[i]=MakePeak(smooth[i].frequency,smooth[i].gainDb,smooth[i].q,rate);}initialized=true;}
 static float Run(float x,const Biquad& c,float& z1,float& z2){float y=c.b0*x+z1;z1=c.b1*x-c.a1*y+z2;z2=c.b2*x-c.a2*y;if(std::abs(z1)<1e-20f)z1=0;if(std::abs(z2)<1e-20f)z2=0;return y;}
 void Process(float inL,float inR,float& outL,float& outR,bool enabled){float l=inL,r=inR;for(int i=0;i<EQ_BAND_COUNT;i++){l=Run(l,coeff[i],z1[i][0],z2[i][0]);r=Run(r,coeff[i],z1[i][1],z2[i][1]);}float target=enabled?1.0f:0.0f;wet+=wetStep*(target-wet);outL=inL+(l-inL)*wet;outR=inR+(r-inR)*wet;}
};
constexpr size_t kLimiterDelayCapacity=4096;
struct LimiterProcessor {
 float left[kLimiterDelayCapacity]{},right[kLimiterDelayCapacity]{};
 float peaks[kLimiterDelayCapacity]{};uint64_t peakIndices[kLimiterDelayCapacity]{};uint64_t head=0,tail=0,index=0;
 LimiterSettings smooth=kLimiterDefaults;bool initialized=false;float gain=1.0f,wet=0.0f;double delayFrames=0.0;int rate=48000;
 float attackCoeff=0.0f,releaseCoeff=0.0f,drive=1.0f,makeup=1.0f,ceiling=0.89125094f,wetStep=0.0f;
 void ResetStream(){head=tail=index=0;gain=1.0f;wet=0.0f;initialized=false;delayFrames=0.0;}
 void Update(int sampleRate,UINT32 frames){rate=sampleRate;LimiterSettings t{gLimiterSettings.inputDb.load(std::memory_order_relaxed),gLimiterSettings.thresholdDb.load(std::memory_order_relaxed),gLimiterSettings.ceilingDb.load(std::memory_order_relaxed),gLimiterSettings.attackMs.load(std::memory_order_relaxed),gLimiterSettings.releaseMs.load(std::memory_order_relaxed),gLimiterSettings.lookaheadMs.load(std::memory_order_relaxed),gLimiterSettings.kneeDb.load(std::memory_order_relaxed),gLimiterSettings.outputDb.load(std::memory_order_relaxed),gLimiterSettings.ratio.load(std::memory_order_relaxed)};if(!initialized){smooth=t;delayFrames=t.lookaheadMs*rate/1000.0;initialized=true;}else{float a=(float)(1.0-std::exp(-(double)frames/std::max(1.0,rate*0.05)));smooth.inputDb+=a*(t.inputDb-smooth.inputDb);smooth.thresholdDb+=a*(t.thresholdDb-smooth.thresholdDb);smooth.ceilingDb+=a*(t.ceilingDb-smooth.ceilingDb);smooth.attackMs+=a*(t.attackMs-smooth.attackMs);smooth.releaseMs+=a*(t.releaseMs-smooth.releaseMs);smooth.lookaheadMs+=a*(t.lookaheadMs-smooth.lookaheadMs);smooth.kneeDb+=a*(t.kneeDb-smooth.kneeDb);smooth.outputDb+=a*(t.outputDb-smooth.outputDb);smooth.ratio+=a*(t.ratio-smooth.ratio);delayFrames+=(smooth.lookaheadMs*rate/1000.0-delayFrames)*a;}
  smooth.inputDb=std::clamp(smooth.inputDb,-12.0f,18.0f);smooth.thresholdDb=std::clamp(smooth.thresholdDb,-36.0f,0.0f);smooth.ceilingDb=std::clamp(smooth.ceilingDb,-12.0f,0.0f);smooth.attackMs=std::clamp(smooth.attackMs,0.0f,20.0f);smooth.releaseMs=std::clamp(smooth.releaseMs,10.0f,500.0f);smooth.lookaheadMs=std::clamp(smooth.lookaheadMs,0.0f,10.0f);smooth.kneeDb=std::clamp(smooth.kneeDb,0.0f,12.0f);smooth.outputDb=std::clamp(smooth.outputDb,-12.0f,12.0f);smooth.ratio=std::clamp(smooth.ratio,2.0f,20.0f);
  drive=(float)std::pow(10.0,smooth.inputDb/20.0);makeup=(float)std::pow(10.0,smooth.outputDb/20.0);ceiling=(float)std::pow(10.0,smooth.ceilingDb/20.0);attackCoeff=smooth.attackMs<=0.01f?0.0f:(float)std::exp(-1.0/(smooth.attackMs*0.001*rate));releaseCoeff=(float)std::exp(-1.0/(smooth.releaseMs*0.001*rate));wetStep=(float)(1.0/std::max(1.0,rate*0.005));
 }
 void Process(float inL,float inR,float& outL,float& outR,bool enabled){if(!std::isfinite(inL))inL=0.0f;if(!std::isfinite(inR))inR=0.0f;const uint64_t n=index++;float xL=inL*drive,xR=inR*drive,peak=std::max(std::abs(xL),std::abs(xR));size_t slot=(size_t)(n%kLimiterDelayCapacity);left[slot]=xL;right[slot]=xR;
  while(tail>head&&peaks[(tail-1)%kLimiterDelayCapacity]<=peak)--tail;peaks[tail%kLimiterDelayCapacity]=peak;peakIndices[tail%kLimiterDelayCapacity]=n;++tail;
  uint64_t look=(uint64_t)std::ceil(std::clamp(delayFrames,0.0,10.0*rate/1000.0));uint64_t first=n>look?n-look:0;while(head<tail&&peakIndices[head%kLimiterDelayCapacity]<first)++head;if(!enabled&&wet<=0.0f){gain=1.0f;outL=inL;outR=inR;return;}float detector=head<tail?peaks[head%kLimiterDelayCapacity]:peak;double db=20.0*std::log10(std::max(1.0e-12f,detector));double knee=smooth.kneeDb,threshold=smooth.thresholdDb,half=knee*0.5,reduction=0.0;
  double slope=1.0-1.0/smooth.ratio;if(knee<0.001){if(db>threshold)reduction=-(db-threshold)*slope;}else if(db>threshold+half)reduction=-(db-threshold)*slope;else if(db>threshold-half){double x=db-(threshold-half);reduction=-slope*x*x/(2.0*knee);}
  float wanted=(float)std::pow(10.0,reduction/20.0);float postMakeupPeak=detector*makeup;if(postMakeupPeak>ceiling)wanted=std::min(wanted,ceiling/postMakeupPeak);float coeff=wanted<gain?attackCoeff:releaseCoeff;gain=wanted+(gain-wanted)*coeff;
  double d=std::clamp(delayFrames,0.0,10.0*rate/1000.0);uint64_t whole=(uint64_t)d;double frac=d-whole;float delayedL=0,delayedR=0;if(n>=whole){uint64_t newer=n-whole;float l0=left[newer%kLimiterDelayCapacity],r0=right[newer%kLimiterDelayCapacity];if(frac>1e-6&&newer>0){float l1=left[(newer-1)%kLimiterDelayCapacity],r1=right[(newer-1)%kLimiterDelayCapacity];delayedL=(float)(l0+(l1-l0)*frac);delayedR=(float)(r0+(r1-r0)*frac);}else{delayedL=l0;delayedR=r0;}}
  float limL=delayedL*gain*makeup,limR=delayedR*gain*makeup;limL=std::clamp(limL,-ceiling,ceiling);limR=std::clamp(limR,-ceiling,ceiling);wet=enabled?std::min(1.0f,wet+wetStep):std::max(0.0f,wet-wetStep);outL=inL+(limL-inL)*wet;outR=inR+(limR-inR)*wet;if(enabled){outL=std::clamp(outL,-ceiling,ceiling);outR=std::clamp(outR,-ceiling,ceiling);}
 }
 float ReductionDb()const{return gain>1.0e-6f?std::max(0.0f,-20.0f*std::log10(gain)):120.0f;}
};
struct Recorder {
 std::vector<float> queue; size_t capacity=0; int rate=0; std::wstring basePath;
 std::atomic<uint64_t> readFrame{0},writeFrame{0},dropped{0},recordedFrames{0};std::atomic<uint32_t> segmentCount{0};
 std::atomic<uint64_t> discontinuities{0},timestampErrors{0};
 std::atomic<bool> accepting{true},producerStopped{false};HANDLE producerWakeEvent=nullptr; std::atomic<RecordState> state{RecordState::Starting};
 std::thread writer;
};
std::atomic<RecordState> gLastRecordState{RecordState::Idle};
std::atomic<uint64_t> gLastDropped{0};
std::atomic<uint64_t> gLastDiscontinuities{0},gLastTimestampErrors{0};
std::atomic<uint64_t> gLastRecordedFrames{0};std::atomic<uint32_t> gLastSegmentCount{0};std::atomic<int> gLastRecordRate{0};
void RequestProducerStop(Recorder* rec){rec->accepting.store(false,std::memory_order_release);if(rec->producerWakeEvent)SetEvent(rec->producerWakeEvent);}
HRESULT MakeEnumerator(Ptr<IMMDeviceEnumerator>& e){return CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,__uuidof(IMMDeviceEnumerator),(void**)e.put());}
bool OpenClient(const std::wstring& id, Ptr<IAudioClient>& c, Ptr<IMMDevice>& d, std::wstring& err){
 Ptr<IMMDeviceEnumerator> en; HRESULT hr=MakeEnumerator(en); if(FAILED(hr)){err=L"WASAPI-Geräteauflistung fehlgeschlagen.";return false;}
 hr=en->GetDevice(id.c_str(),d.put()); if(FAILED(hr)){err=L"Gerät ist nicht mehr verfügbar. Bitte Geräte aktualisieren.";return false;}
 hr=d->Activate(__uuidof(IAudioClient),CLSCTX_ALL,nullptr,(void**)c.put()); if(FAILED(hr)){err=L"Audio-Client konnte nicht geöffnet werden.";return false;} return true;
}
WAVEFORMATEXTENSIBLE MakeFormat(int rate,int channels=2,int bits=32,bool floating=true){
 WAVEFORMATEXTENSIBLE f{}; f.Format.wFormatTag=WAVE_FORMAT_EXTENSIBLE; f.Format.nChannels=(WORD)channels; f.Format.nSamplesPerSec=rate; f.Format.wBitsPerSample=(WORD)bits; f.Format.nBlockAlign=(WORD)(channels*bits/8); f.Format.nAvgBytesPerSec=rate*f.Format.nBlockAlign; f.Format.cbSize=22; f.Samples.wValidBitsPerSample=(WORD)bits; f.dwChannelMask=channels==1?SPEAKER_FRONT_CENTER:(SPEAKER_FRONT_LEFT|SPEAKER_FRONT_RIGHT); f.SubFormat=floating?KSDATAFORMAT_SUBTYPE_IEEE_FLOAT:KSDATAFORMAT_SUBTYPE_PCM; return f;
}
bool Supports(IAudioClient* c,int rate){auto f=MakeFormat(rate); WAVEFORMATEX* closest=nullptr; HRESULT h=c->IsFormatSupported(AUDCLNT_SHAREMODE_SHARED,&f.Format,&closest); if(closest)CoTaskMemFree(closest); return h==S_OK;}
bool SupportsVariant(IAudioClient* c,int rate,int channels,int bits,bool floating){auto f=MakeFormat(rate,channels,bits,floating);WAVEFORMATEX* closest=nullptr;HRESULT h=c->IsFormatSupported(AUDCLNT_SHAREMODE_SHARED,&f.Format,&closest);if(closest)CoTaskMemFree(closest);return h==S_OK;}
int SelectRate(IAudioClient* c){
 WAVEFORMATEX* mix=nullptr;if(SUCCEEDED(c->GetMixFormat(&mix))&&mix){int rate=(int)mix->nSamplesPerSec;CoTaskMemFree(mix);if(rate>0&&Supports(c,rate))return rate;}
 for(int rate:{48000,44100})if(Supports(c,rate))return rate;
 for(auto it=std::rbegin(rates);it!=std::rend(rates);++it)if(Supports(c,*it))return *it;
 return 0;
}
int SelectCommonRate(IAudioClient* a,IAudioClient* b){int ar=SelectRate(a),br=SelectRate(b);if(ar&&ar==br)return ar;for(int rate:{48000,44100})if(Supports(a,rate)&&Supports(b,rate))return rate;for(auto it=std::rbegin(rates);it!=std::rend(rates);++it)if(Supports(a,*it)&&Supports(b,*it))return *it;return 0;}
struct Runtime {
 Ptr<IAudioClient> inClient,outClient; Ptr<IAudioCaptureClient> capture; Ptr<IAudioRenderClient> render;
 HANDLE inEvent=nullptr,outEvent=nullptr,stopEvent=nullptr,recordStopEvent=nullptr; std::thread worker;
 int inputRate=0,outputRate=0,bufferMs=10; UINT32 inFrames=0,outFrames=0; REFERENCE_TIME inLatency=0,outLatency=0;bool inLatencyValid=false,outLatencyValid=false;std::vector<float> resampleTable;
 std::vector<float> playbackScratch,recordScratch;
 std::atomic<Recorder*> recorder{nullptr}; Recorder* currentRecorder=nullptr; std::vector<std::unique_ptr<Recorder>> recorders;
 ~Runtime(){if(inEvent)CloseHandle(inEvent);if(outEvent)CloseHandle(outEvent);if(stopEvent)CloseHandle(stopEvent);if(recordStopEvent)CloseHandle(recordStopEvent);}
};
std::unique_ptr<Runtime> g; std::atomic<bool> gRunning{false};
bool PrepareResampler(Runtime& r){
 if(r.inputRate==r.outputRate)return true;
 r.resampleTable.resize((kPhases+1)*kTaps);double cutoff=std::min(1.0,(double)r.outputRate/r.inputRate)*0.94;constexpr double pi=3.14159265358979323846;
 for(size_t p=0;p<=kPhases;p++){double phase=(double)p/kPhases,sum=0;
  for(size_t t=0;t<kTaps;t++){double x=((double)t-(double)kCenter)-phase;double z=cutoff*x;double sinc=std::abs(z)<1e-12?1.0:std::sin(pi*z)/(pi*z);double window=0.42-0.5*std::cos(2*pi*t/(kTaps-1))+0.08*std::cos(4*pi*t/(kTaps-1));double v=cutoff*sinc*window;r.resampleTable[p*kTaps+t]=(float)v;sum+=v;}
  if(std::abs(sum)<1e-12)return false;for(size_t t=0;t<kTaps;t++)r.resampleTable[p*kTaps+t]=(float)(r.resampleTable[p*kTaps+t]/sum);
 }return true;
}
void PutU16(BYTE* p,uint16_t v){p[0]=(BYTE)v;p[1]=(BYTE)(v>>8);}
void PutU32(BYTE* p,uint32_t v){p[0]=(BYTE)v;p[1]=(BYTE)(v>>8);p[2]=(BYTE)(v>>16);p[3]=(BYTE)(v>>24);}
bool WriteAll(HANDLE file,const void* bytes,DWORD count){const BYTE* p=(const BYTE*)bytes;while(count){DWORD done=0;if(!WriteFile(file,p,count,&done,nullptr)||done==0)return false;p+=done;count-=done;}return true;}
std::wstring SegmentPath(const std::wstring& base,uint32_t index){std::wstringstream s;s<<base<<L'_'<<std::setw(4)<<std::setfill(L'0')<<index<<L".wav";return s.str();}
HANDLE OpenSegment(Recorder* rec,uint32_t index){std::wstring path=SegmentPath(rec->basePath,index);HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);if(file==INVALID_HANDLE_VALUE)return file;BYTE blank[44]{};if(!WriteAll(file,blank,sizeof(blank))){CloseHandle(file);DeleteFileW(path.c_str());return INVALID_HANDLE_VALUE;}rec->segmentCount.store(index,std::memory_order_release);return file;}
bool FinalizeSegment(HANDLE file,int rate,uint32_t dataBytes){BYTE h[44]{};memcpy(h,"RIFF",4);PutU32(h+4,36+dataBytes);memcpy(h+8,"WAVEfmt ",8);PutU32(h+16,16);PutU16(h+20,3);PutU16(h+22,2);PutU32(h+24,(uint32_t)rate);PutU32(h+28,(uint32_t)rate*8);PutU16(h+32,8);PutU16(h+34,32);memcpy(h+36,"data",4);PutU32(h+40,dataBytes);LARGE_INTEGER zero{};return SetFilePointerEx(file,zero,nullptr,FILE_BEGIN)&&WriteAll(file,h,sizeof(h))&&FlushFileBuffers(file);}
void WriterMain(Recorder* rec){
 constexpr uint64_t maxSegmentData=0x7ffff000ULL;HANDLE file=OpenSegment(rec,1);if(file==INVALID_HANDLE_VALUE){RequestProducerStop(rec);rec->state=RecordState::Failed;return;}
 RecordState expected=RecordState::Starting;rec->state.compare_exchange_strong(expected,RecordState::Recording,std::memory_order_acq_rel);uint32_t segment=1,dataBytes=0;float chunk[4096*2];bool okay=true;
 while(okay){
  uint64_t rd=rec->readFrame.load(std::memory_order_relaxed),wr=rec->writeFrame.load(std::memory_order_acquire);
  if(rd<wr){uint64_t remain=(maxSegmentData-dataBytes)/8;if(!remain){if(!FinalizeSegment(file,rec->rate,dataBytes)){RequestProducerStop(rec);rec->state=RecordState::Failed;okay=false;break;}CloseHandle(file);file=INVALID_HANDLE_VALUE;if(segment==UINT32_MAX){RequestProducerStop(rec);rec->state=RecordState::Failed;okay=false;break;}file=OpenSegment(rec,++segment);if(file==INVALID_HANDLE_VALUE){RequestProducerStop(rec);rec->state=RecordState::Failed;okay=false;break;}dataBytes=0;continue;}
   size_t n=(size_t)std::min<uint64_t>({4096,wr-rd,remain});for(size_t i=0;i<n;i++){size_t slot=(size_t)((rd+i)%rec->capacity);chunk[i*2]=rec->queue[slot*2];chunk[i*2+1]=rec->queue[slot*2+1];}rec->readFrame.store(rd+n,std::memory_order_release);
   DWORD bytes=(DWORD)(n*8);if(!WriteAll(file,chunk,bytes)){LARGE_INTEGER end{};end.QuadPart=44+dataBytes;SetFilePointerEx(file,end,nullptr,FILE_BEGIN);SetEndOfFile(file);RequestProducerStop(rec);rec->state=RecordState::Failed;okay=false;break;}dataBytes+=bytes;rec->recordedFrames.fetch_add(n,std::memory_order_relaxed);
  }else if(!rec->accepting.load(std::memory_order_acquire)&&rec->producerStopped.load(std::memory_order_acquire))break;
  else Sleep(3);
 }
 if(file!=INVALID_HANDLE_VALUE){if(!FinalizeSegment(file,rec->rate,dataBytes)){RequestProducerStop(rec);rec->state=RecordState::Failed;}CloseHandle(file);}
 if(rec->state.load()!=RecordState::Failed)rec->state=rec->dropped.load()?RecordState::Dropped:RecordState::Complete;
}
void QueueRecording(Runtime* r,const float* src,UINT32 frames,bool silent){
 Recorder* rec=r->recorder.load(std::memory_order_acquire);if(!rec||!rec->accepting.load(std::memory_order_acquire))return;
 uint64_t wr=rec->writeFrame.load(std::memory_order_relaxed),rd=rec->readFrame.load(std::memory_order_acquire);
 size_t freeFrames=rec->capacity-(size_t)std::min<uint64_t>(rec->capacity,wr-rd);size_t n=std::min<size_t>(frames,freeFrames);
 for(size_t i=0;i<n;i++){size_t slot=(size_t)((wr+i)%rec->capacity);rec->queue[slot*2]=silent?0.0f:src[i*2];rec->queue[slot*2+1]=silent?0.0f:src[i*2+1];}
 rec->writeFrame.store(wr+n,std::memory_order_release);if(n<frames)rec->dropped.fetch_add(frames-n,std::memory_order_relaxed);
}
void Worker(Runtime* r){
 HRESULT init=CoInitializeEx(nullptr,COINIT_MULTITHREADED); (void)init;
 // Prefer draining the render endpoint when both audio events are signalled.
 HANDLE handles[]={r->stopEvent,r->outEvent,r->inEvent,r->recordStopEvent}; constexpr size_t cap=16384;
 float* ring=new(std::nothrow) float[cap*2]; if(!ring){Recorder* rec=r->recorder.load(std::memory_order_acquire);if(rec)rec->producerStopped.store(true,std::memory_order_release);gRunning=false;if(init==S_OK||init==S_FALSE)CoUninitialize();return;}
 EqProcessor eqPlayback,eqRecording;LimiterProcessor limiterPlayback,limiterRecording;Recorder* previousRecorder=nullptr;
 double rd=0.0; uint64_t wr=0; bool failed=false;float renderGate=0.0f;
 while(gRunning.load(std::memory_order_relaxed)){
  DWORD w=WaitForMultipleObjects(4,handles,FALSE,1000); if(w==WAIT_OBJECT_0)break;
  if(w==WAIT_FAILED||w==WAIT_TIMEOUT) {if(w==WAIT_FAILED)failed=true; if(failed)break; continue;}
  if(w==WAIT_OBJECT_0+2){
   UINT32 packets=0; if(FAILED(r->capture->GetNextPacketSize(&packets))){failed=true;break;}
   while(packets){BYTE* data=nullptr;UINT32 frames=0;DWORD flags=0; if(FAILED(r->capture->GetBuffer(&data,&frames,&flags,nullptr,nullptr))){failed=true;break;}
    const float* src=(const float*)data;bool silent=(flags&AUDCLNT_BUFFERFLAGS_SILENT)!=0;
    if(frames>r->playbackScratch.size()/2){r->capture->ReleaseBuffer(frames);failed=true;break;}
    eqPlayback.Update(r->inputRate,frames);eqRecording.Update(r->inputRate,frames);bool eqPlay=gEqPlayback.load(std::memory_order_relaxed),eqRecord=gEqRecording.load(std::memory_order_relaxed);Recorder* activeRecorder=r->recorder.load(std::memory_order_acquire);bool recording=activeRecorder&&activeRecorder->accepting.load(std::memory_order_acquire);bool limRecord=gLimiterRecording.load(std::memory_order_relaxed);
    if(recording){if(flags&AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY)activeRecorder->discontinuities.fetch_add(1,std::memory_order_relaxed);if(flags&AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR)activeRecorder->timestampErrors.fetch_add(1,std::memory_order_relaxed);}
    if(recording&&activeRecorder!=previousRecorder)limiterRecording.ResetStream();previousRecorder=recording?activeRecorder:nullptr;
    if(recording)limiterRecording.Update(r->inputRate,frames);
    double inSumL=0,inSumR=0,inMaxL=0,inMaxR=0;
    for(UINT32 i=0;i<frames;i++){float l=silent?0.0f:src[i*2],rr=silent?0.0f:src[i*2+1],pl,pr,rl,rrr,ll,lr;if(!std::isfinite(l))l=0.0f;if(!std::isfinite(rr))rr=0.0f;inMaxL=std::max(inMaxL,(double)std::abs(l));inMaxR=std::max(inMaxR,(double)std::abs(rr));inSumL+=(double)l*l;inSumR+=(double)rr*rr;eqPlayback.Process(l,rr,pl,pr,eqPlay);eqRecording.Process(l,rr,rl,rrr,eqRecord);if(recording)limiterRecording.Process(rl,rrr,ll,lr,limRecord);else{ll=rl;lr=rrr;}r->playbackScratch[i*2]=pl;r->playbackScratch[i*2+1]=pr;r->recordScratch[i*2]=ll;r->recordScratch[i*2+1]=lr;}
    if(frames){gInputPeakL.store(ToDbfs(inMaxL),std::memory_order_relaxed);gInputPeakR.store(ToDbfs(inMaxR),std::memory_order_relaxed);gInputRmsL.store(ToDbfs(std::sqrt(inSumL/frames)),std::memory_order_relaxed);gInputRmsR.store(ToDbfs(std::sqrt(inSumR/frames)),std::memory_order_relaxed);}
    gLimiterRecordingReduction.store(recording&&limRecord?limiterRecording.ReductionDb():0.0f,std::memory_order_relaxed);
    QueueRecording(r,r->recordScratch.data(),frames,false);
    const float* routed=r->playbackScratch.data();
    for(UINT32 i=0;i<frames;i++) {uint64_t next=wr+1;uint64_t oldest=rd>(double)kCenter?(uint64_t)rd-kCenter:0;if(next-oldest<cap){ring[(wr%cap)*2]=routed[i*2];ring[(wr%cap)*2+1]=routed[i*2+1];wr=next;} }
    if(FAILED(r->capture->ReleaseBuffer(frames))){failed=true;break;} if(FAILED(r->capture->GetNextPacketSize(&packets))){failed=true;break;}
   }
   if(failed)break;
  }
  if(w==WAIT_OBJECT_0+1){
   UINT32 padding=0;if(FAILED(r->outClient->GetCurrentPadding(&padding))){failed=true;break;} UINT32 avail=r->outFrames-padding;
   if(avail){BYTE* dst=nullptr;if(FAILED(r->render->GetBuffer(avail,&dst))){failed=true;break;} float* out=(float*)dst;
     const double target=std::max(128.0,r->inputRate*r->bufferMs/1000.0+(r->inputRate==r->outputRate?0.0:(double)kCenter));const double nominalStep=(double)r->inputRate/r->outputRate;
    limiterPlayback.Update(r->outputRate,avail);bool limPlay=gLimiterPlayback.load(std::memory_order_relaxed);double outSumL=0,outSumR=0,outMaxL=0,outMaxR=0;
    for(UINT32 i=0;i<avail;i++){
      float rawL=0.0f,rawR=0.0f;bool haveInput=false;
      if(r->inputRate==r->outputRate){
       if(rd+1.0<wr){uint64_t a=(uint64_t)rd,b=a+1;double frac=rd-a;float l0=ring[(a%cap)*2],r0=ring[(a%cap)*2+1],l1=ring[(b%cap)*2],r1=ring[(b%cap)*2+1];rawL=(float)(l0+(l1-l0)*frac);rawR=(float)(r0+(r1-r0)*frac);double fill=(double)wr-rd;double correction=std::clamp((fill-target)*0.000001,-0.001,0.001);rd+=1.0+correction;haveInput=true;}
      }else if(rd+kCenter+1.0<wr){
       uint64_t base=(uint64_t)rd;double frac=rd-base;size_t phase=(size_t)(frac*kPhases);double phaseFrac=frac*kPhases-phase;const float* c0=r->resampleTable.data()+phase*kTaps;const float* c1=c0+kTaps;double left=0,right=0;
       for(size_t t=0;t<kTaps;t++){int64_t index=(int64_t)base+(int64_t)t-(int64_t)kCenter;float sl=0,sr=0;if(index>=0){size_t slot=(size_t)((uint64_t)index%cap);sl=ring[slot*2];sr=ring[slot*2+1];}double coeff=c0[t]+(c1[t]-c0[t])*phaseFrac;left+=sl*coeff;right+=sr*coeff;}
       rawL=(float)left;rawR=(float)right;double fill=(double)wr-rd;double correction=std::clamp((fill-target)*0.000001,-0.001,0.001);rd+=nominalStep*(1.0+correction);haveInput=true;
      }
      limiterPlayback.Process(rawL,rawR,out[i*2],out[i*2+1],limPlay);
      const float gateStep=1.0f/std::max(1.0f,r->outputRate*0.003f);renderGate=haveInput?std::min(1.0f,renderGate+gateStep):std::max(0.0f,renderGate-gateStep);out[i*2]*=renderGate;out[i*2+1]*=renderGate;
      outMaxL=std::max(outMaxL,(double)std::abs(out[i*2]));outMaxR=std::max(outMaxR,(double)std::abs(out[i*2+1]));outSumL+=(double)out[i*2]*out[i*2];outSumR+=(double)out[i*2+1]*out[i*2+1];
    }
    if(avail){gOutputPeakL.store(ToDbfs(outMaxL),std::memory_order_relaxed);gOutputPeakR.store(ToDbfs(outMaxR),std::memory_order_relaxed);gOutputRmsL.store(ToDbfs(std::sqrt(outSumL/avail)),std::memory_order_relaxed);gOutputRmsR.store(ToDbfs(std::sqrt(outSumR/avail)),std::memory_order_relaxed);}
    gLimiterPlaybackReduction.store(limPlay?limiterPlayback.ReductionDb():0.0f,std::memory_order_relaxed);
    if(FAILED(r->render->ReleaseBuffer(avail,0))){failed=true;break;}
   }
  }
  if(w==WAIT_OBJECT_0+3){Recorder* rec=r->recorder.load(std::memory_order_acquire);if(rec&&!rec->accepting.load(std::memory_order_acquire))rec->producerStopped.store(true,std::memory_order_release);}
 }
 Recorder* activeRecorder=r->recorder.load(std::memory_order_acquire);if(activeRecorder)activeRecorder->producerStopped.store(true,std::memory_order_release);delete[] ring; gRunning=false; if(init==S_OK||init==S_FALSE)CoUninitialize();
}
}

bool EnumerateDevices(bool capture,std::vector<AudioDevice>& out,std::wstring& error){
 out.clear();Ptr<IMMDeviceEnumerator> en;HRESULT h=MakeEnumerator(en);if(FAILED(h)){error=L"Windows-Audio konnte nicht initialisiert werden.";return false;}
 Ptr<IMMDeviceCollection> col;h=en->EnumAudioEndpoints(capture?eCapture:eRender,DEVICE_STATE_ACTIVE,col.put());if(FAILED(h)){error=L"Audio-Geräte konnten nicht aufgelistet werden.";return false;}
 UINT n=0;col->GetCount(&n);for(UINT i=0;i<n;i++){Ptr<IMMDevice>d; if(FAILED(col->Item(i,d.put())))continue;LPWSTR id=nullptr;if(FAILED(d->GetId(&id)))continue;
  Ptr<IPropertyStore> ps;std::wstring name=L"Unbenanntes Gerät";if(SUCCEEDED(d->OpenPropertyStore(STGM_READ,ps.put()))){PROPVARIANT v;PropVariantInit(&v);if(SUCCEEDED(ps->GetValue(PKEY_Device_FriendlyName,&v))&&v.vt==VT_LPWSTR&&v.pwszVal)name=v.pwszVal;PropVariantClear(&v);}
  out.push_back({id,name});CoTaskMemFree(id);
 }return true;
}
bool InspectDevice(const std::wstring& id,DeviceFormatInfo& info,std::wstring& error){
 Ptr<IAudioClient> c;Ptr<IMMDevice>d;if(!OpenClient(id,c,d,error))return false;
 WAVEFORMATEX* mix=nullptr; if(SUCCEEDED(c->GetMixFormat(&mix))){std::wstringstream s;s<<L"Windows-Mixformat: "<<mix->nSamplesPerSec<<L" Hz, "<<mix->nChannels<<L" Kanal(e), "<<mix->wBitsPerSample<<L" Bit";info.text=s.str();CoTaskMemFree(mix);}
 info.commonRates.clear();info.capabilities.clear();
 for(int rate:rates){bool stereoFloat=Supports(c,rate);if(stereoFloat)info.commonRates.push_back(rate);
  for(int ch:{1,2})for(auto spec:{std::pair<int,bool>{32,true},{16,false}})if(SupportsVariant(c,rate,ch,spec.first,spec.second)){
   if(!info.capabilities.empty())info.capabilities+=L"\r\n";
   info.capabilities+=std::to_wstring(rate)+L" Hz · "+std::to_wstring(ch)+L" ch · "+(spec.second?L"Float32":L"PCM16");
  }
 }
 if(info.capabilities.empty())info.capabilities=L"Keine der geprüften Kombinationen wird akzeptiert.";return true;
}
bool StartRoute(const std::wstring& inputId,const std::wstring& outputId,int bufferMs,bool allowResampling,std::wstring& status,std::wstring& error){
 StopRoute();gLastRecordState=RecordState::Idle;gLastDropped=0;gLastDiscontinuities=0;gLastTimestampErrors=0;gLastRecordedFrames=0;gLastSegmentCount=0;gLastRecordRate=0;auto r=std::make_unique<Runtime>();r->bufferMs=bufferMs;Ptr<IMMDevice> id,od;
 if(!OpenClient(inputId,r->inClient,id,error)||!OpenClient(outputId,r->outClient,od,error))return false;
 int commonRate=SelectCommonRate(r->inClient,r->outClient);
 if(allowResampling){r->inputRate=SelectRate(r->inClient);r->outputRate=SelectRate(r->outClient);if(!r->inputRate||!r->outputRate){error=L"Mindestens ein Gerat akzeptiert kein getestetes Float32-Stereoformat.";return false;}}
 else {if(!commonRate){error=L"Resampling ist ausgeschaltet und die Gerate haben keine gemeinsame WASAPI-Rate. Aktiviere die optionale Sampleratenumwandlung.";return false;}r->inputRate=r->outputRate=commonRate;}
 if(!PrepareResampler(*r)){error=L"Resampler konnte nicht vorbereitet werden.";return false;}
 auto inFmt=MakeFormat(r->inputRate),outFmt=MakeFormat(r->outputRate);REFERENCE_TIME duration=std::max<REFERENCE_TIME>(10000,bufferMs*10000LL);
  r->inEvent=CreateEventW(nullptr,FALSE,FALSE,nullptr);r->outEvent=CreateEventW(nullptr,FALSE,FALSE,nullptr);r->stopEvent=CreateEventW(nullptr,TRUE,FALSE,nullptr);r->recordStopEvent=CreateEventW(nullptr,FALSE,FALSE,nullptr);
  if(!r->inEvent||!r->outEvent||!r->stopEvent||!r->recordStopEvent){error=L"Audioereignisse konnten nicht angelegt werden.";return false;}
 DWORD flags=AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
 HRESULT h=r->inClient->Initialize(AUDCLNT_SHAREMODE_SHARED,flags,duration,0,&inFmt.Format,nullptr);if(FAILED(h)){error=L"Eingangsstream konnte nicht gestartet werden (HRESULT "+std::to_wstring((unsigned)h)+L").";return false;}
 h=r->outClient->Initialize(AUDCLNT_SHAREMODE_SHARED,flags,duration,0,&outFmt.Format,nullptr);if(FAILED(h)){error=L"Ausgangsstream konnte nicht gestartet werden (HRESULT "+std::to_wstring((unsigned)h)+L").";return false;}
 h=r->inClient->SetEventHandle(r->inEvent);if(FAILED(h)){error=L"Aufnahme-Ereignis konnte nicht eingerichtet werden.";return false;}
 h=r->outClient->SetEventHandle(r->outEvent);if(FAILED(h)){error=L"Wiedergabe-Ereignis konnte nicht eingerichtet werden.";return false;}
 h=r->inClient->GetService(__uuidof(IAudioCaptureClient),(void**)r->capture.put());if(FAILED(h)){error=L"WASAPI-Aufnahmepuffer ist nicht verfugbar.";return false;}
 h=r->outClient->GetService(__uuidof(IAudioRenderClient),(void**)r->render.put());if(FAILED(h)){error=L"WASAPI-Wiedergabepuffer ist nicht verfugbar.";return false;}
 h=r->outClient->GetBufferSize(&r->outFrames);if(FAILED(h)||!r->outFrames){error=L"WASAPI-Puffergröße konnte nicht ermittelt werden.";return false;}
 h=r->inClient->GetBufferSize(&r->inFrames);if(FAILED(h)){error=L"Aufnahmepuffergröße konnte nicht ermittelt werden.";return false;}
 r->playbackScratch.resize((size_t)r->inFrames*2);r->recordScratch.resize((size_t)r->inFrames*2);
 r->inLatencyValid=SUCCEEDED(r->inClient->GetStreamLatency(&r->inLatency));r->outLatencyValid=SUCCEEDED(r->outClient->GetStreamLatency(&r->outLatency));
 BYTE* initial=nullptr;h=r->render->GetBuffer(r->outFrames,&initial);if(FAILED(h)){error=L"Wiedergabepuffer konnte nicht vorbereitet werden.";return false;}
 h=r->render->ReleaseBuffer(r->outFrames,AUDCLNT_BUFFERFLAGS_SILENT);if(FAILED(h)){error=L"Wiedergabepuffer konnte nicht freigegeben werden.";return false;}
 h=r->outClient->Start();if(FAILED(h)){error=L"Wiedergabe konnte nicht starten.";return false;}h=r->inClient->Start();if(FAILED(h)){r->outClient->Stop();error=L"Aufnahme konnte nicht starten.";return false;}
 gRunning=true;r->worker=std::thread(Worker,r.get());std::wstringstream s;s<<L"Aktiv · WASAPI Shared · Float32 Stereo · Eingang "<<r->inputRate<<L" Hz -> Ausgang "<<r->outputRate<<L" Hz"<<(r->inputRate==r->outputRate?L" (gleiche Rate)":L" (Resampling aktiv)")<<L" · angefordert "<<bufferMs<<L" ms · Puffer Capture/Render "<<r->inFrames<<L"/"<<r->outFrames<<L" Frames ("<<(1000.0*r->inFrames/r->inputRate)<<L"/"<<(1000.0*r->outFrames/r->outputRate)<<L" ms) · WASAPI GetStreamLatency Capture/Render ";if(r->inLatencyValid)s<<(r->inLatency/10000.0)<<L"/";else s<<L"n/a/";if(r->outLatencyValid)s<<(r->outLatency/10000.0)<<L" ms";else s<<L"n/a ms";status=s.str();g=std::move(r);return true;
}void StopRoute(){if(!g)return;
 if(g->currentRecorder){auto st=g->currentRecorder->state.load();if(st==RecordState::Starting||st==RecordState::Recording)g->currentRecorder->state=RecordState::Stopping;g->currentRecorder->accepting=false;}
 gRunning=false;SetEvent(g->stopEvent);if(g->worker.joinable())g->worker.join();
 for(auto& rec:g->recorders){rec->accepting=false;if(rec->writer.joinable())rec->writer.join();}
 if(g->currentRecorder){gLastRecordState=g->currentRecorder->state.load();gLastDropped=g->currentRecorder->dropped.load();gLastDiscontinuities=g->currentRecorder->discontinuities.load();gLastTimestampErrors=g->currentRecorder->timestampErrors.load();gLastRecordedFrames=g->currentRecorder->recordedFrames.load();gLastSegmentCount=g->currentRecorder->segmentCount.load();gLastRecordRate=g->currentRecorder->rate;}
 g->inClient->Stop();g->outClient->Stop();g.reset();}
bool RouteRunning(){return gRunning.load();}
bool StartRecording(const std::wstring& path,std::wstring& error){
 if(!g||!gRunning){error=L"Starte zuerst die Audioverbindung.";return false;}
 if(g->currentRecorder){auto st=g->currentRecorder->state.load();if(st==RecordState::Starting||st==RecordState::Recording||st==RecordState::Stopping){error=L"Eine Aufnahme läuft bereits oder wird gerade abgeschlossen.";return false;}}
 try{
  std::wstring base=path;size_t slash=base.find_last_of(L"\\/");size_t dot=base.find_last_of(L'.');if(dot!=std::wstring::npos&&(slash==std::wstring::npos||dot>slash))base.resize(dot);if(base.size()>=5&&base.compare(base.size()-5,5,L"_0001")==0)base.resize(base.size()-5);std::wstring firstSegment=SegmentPath(base,1);if(GetFileAttributesW(firstSegment.c_str())!=INVALID_FILE_ATTRIBUTES){error=L"Das erste Segment existiert bereits: "+firstSegment+L". Bitte wähle einen anderen Basisnamen; bestehende Aufnahmen werden nie überschrieben.";return false;}
  auto rec=std::make_unique<Recorder>();rec->rate=g->inputRate;rec->basePath=std::move(base);rec->capacity=(size_t)g->inputRate*10;rec->queue.resize(rec->capacity*2);
  Recorder* ptr=rec.get();ptr->producerWakeEvent=g->recordStopEvent;g->recorders.push_back(std::move(rec));ptr->writer=std::thread(WriterMain,ptr);g->currentRecorder=ptr;g->recorder.store(ptr,std::memory_order_release);gLastRecordState=RecordState::Starting;gLastDropped=0;gLastDiscontinuities=0;gLastTimestampErrors=0;gLastRecordedFrames=0;gLastSegmentCount=0;gLastRecordRate=g->inputRate;return true;
 }catch(...){error=L"Aufnahme konnte nicht vorbereitet werden (Speicher oder Thread nicht verfügbar).";return false;}
}
void StopRecording(){if(!g||!g->currentRecorder)return;auto* r=g->currentRecorder;auto st=r->state.load();if(st==RecordState::Starting||st==RecordState::Recording){r->state=RecordState::Stopping;RequestProducerStop(r);}}
RecordState GetRecordState(){return g&&g->currentRecorder?g->currentRecorder->state.load():gLastRecordState.load();}
uint64_t GetRecordDroppedFrames(){return g&&g->currentRecorder?g->currentRecorder->dropped.load():gLastDropped.load();}
uint64_t GetRecordDiscontinuities(){return g&&g->currentRecorder?g->currentRecorder->discontinuities.load():gLastDiscontinuities.load();}
uint64_t GetRecordTimestampErrors(){return g&&g->currentRecorder?g->currentRecorder->timestampErrors.load():gLastTimestampErrors.load();}
uint64_t GetRecordFrames(){return g&&g->currentRecorder?g->currentRecorder->recordedFrames.load():gLastRecordedFrames.load();}
uint32_t GetRecordSegmentCount(){return g&&g->currentRecorder?g->currentRecorder->segmentCount.load():gLastSegmentCount.load();}
int GetRecordSampleRate(){return g&&g->currentRecorder?g->currentRecorder->rate:gLastRecordRate.load();}
void SetEqDestinations(bool playback,bool recording){gEqPlayback.store(playback,std::memory_order_relaxed);gEqRecording.store(recording,std::memory_order_relaxed);}
void SetEqBand(int band,EqBandSettings settings){if(band<0||band>=EQ_BAND_COUNT)return;settings.frequency=std::clamp(settings.frequency,20.0f,20000.0f);settings.gainDb=std::clamp(settings.gainDb,-18.0f,18.0f);settings.q=std::clamp(settings.q,0.3f,10.0f);gEqBands[band].frequency.store(settings.frequency,std::memory_order_relaxed);gEqBands[band].gain.store(settings.gainDb,std::memory_order_relaxed);gEqBands[band].q.store(settings.q,std::memory_order_relaxed);}
EqBandSettings GetEqBand(int band){if(band<0||band>=EQ_BAND_COUNT)return {1000.0f,0.0f,1.0f};return {gEqBands[band].frequency.load(std::memory_order_relaxed),gEqBands[band].gain.load(std::memory_order_relaxed),gEqBands[band].q.load(std::memory_order_relaxed)};}
int GetEqDisplayRate(){return g?g->inputRate:48000;}
void SetLimiterDestinations(bool playback,bool recording){gLimiterPlayback.store(playback,std::memory_order_relaxed);gLimiterRecording.store(recording,std::memory_order_relaxed);}
void ResetLimiterSettings(){SetLimiterSettings(kLimiterDefaults);SetLimiterDestinations(false,false);gLimiterPlaybackReduction.store(0.0f,std::memory_order_relaxed);gLimiterRecordingReduction.store(0.0f,std::memory_order_relaxed);}
void SetLimiterSettings(LimiterSettings s){s.inputDb=std::clamp(s.inputDb,-12.0f,18.0f);s.thresholdDb=std::clamp(s.thresholdDb,-36.0f,0.0f);s.ceilingDb=std::clamp(s.ceilingDb,-12.0f,0.0f);s.attackMs=std::clamp(s.attackMs,0.0f,20.0f);s.releaseMs=std::clamp(s.releaseMs,10.0f,500.0f);s.lookaheadMs=std::clamp(s.lookaheadMs,0.0f,10.0f);s.kneeDb=std::clamp(s.kneeDb,0.0f,12.0f);s.outputDb=std::clamp(s.outputDb,-12.0f,12.0f);s.ratio=std::clamp(s.ratio,2.0f,20.0f);gLimiterSettings.inputDb.store(s.inputDb,std::memory_order_relaxed);gLimiterSettings.thresholdDb.store(s.thresholdDb,std::memory_order_relaxed);gLimiterSettings.ceilingDb.store(s.ceilingDb,std::memory_order_relaxed);gLimiterSettings.attackMs.store(s.attackMs,std::memory_order_relaxed);gLimiterSettings.releaseMs.store(s.releaseMs,std::memory_order_relaxed);gLimiterSettings.lookaheadMs.store(s.lookaheadMs,std::memory_order_relaxed);gLimiterSettings.kneeDb.store(s.kneeDb,std::memory_order_relaxed);gLimiterSettings.outputDb.store(s.outputDb,std::memory_order_relaxed);gLimiterSettings.ratio.store(s.ratio,std::memory_order_relaxed);}
LimiterSettings GetLimiterSettings(){return {gLimiterSettings.inputDb.load(std::memory_order_relaxed),gLimiterSettings.thresholdDb.load(std::memory_order_relaxed),gLimiterSettings.ceilingDb.load(std::memory_order_relaxed),gLimiterSettings.attackMs.load(std::memory_order_relaxed),gLimiterSettings.releaseMs.load(std::memory_order_relaxed),gLimiterSettings.lookaheadMs.load(std::memory_order_relaxed),gLimiterSettings.kneeDb.load(std::memory_order_relaxed),gLimiterSettings.outputDb.load(std::memory_order_relaxed),gLimiterSettings.ratio.load(std::memory_order_relaxed)};}
float GetLimiterReduction(bool recording){return (recording?gLimiterRecordingReduction:gLimiterPlaybackReduction).load(std::memory_order_relaxed);}
StereoLevel GetInputLevel(){return {gInputPeakL.load(std::memory_order_relaxed),gInputPeakR.load(std::memory_order_relaxed),gInputRmsL.load(std::memory_order_relaxed),gInputRmsR.load(std::memory_order_relaxed)};}
StereoLevel GetOutputLevel(){return {gOutputPeakL.load(std::memory_order_relaxed),gOutputPeakR.load(std::memory_order_relaxed),gOutputRmsL.load(std::memory_order_relaxed),gOutputRmsR.load(std::memory_order_relaxed)};}
float GetEqResponseDb(float frequencyHz,int sampleRate){
 constexpr double pi=3.14159265358979323846;double freq=std::clamp((double)frequencyHz,10.0,std::max(10.0,(double)sampleRate*0.49));double w=2*pi*freq/sampleRate,s1=std::sin(w),c1=std::cos(w),s2=std::sin(2*w),c2=std::cos(2*w),db=0;
 for(int i=0;i<EQ_BAND_COUNT;i++){auto p=GetEqBand(i);auto b=MakePeak(p.frequency,p.gainDb,p.q,sampleRate);double nr=b.b0+b.b1*c1+b.b2*c2,ni=-b.b1*s1-b.b2*s2,dr=1+b.a1*c1+b.a2*c2,di=-b.a1*s1-b.a2*s2;double mag=std::sqrt((nr*nr+ni*ni)/std::max(1e-20,dr*dr+di*di));db+=20*std::log10(std::max(1e-10,mag));}
 return (float)db;
}
