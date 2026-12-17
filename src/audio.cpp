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

template<class T> struct Ptr {
 T* p=nullptr; Ptr()=default; ~Ptr(){ if(p)p->Release(); } Ptr(const Ptr&)=delete; Ptr& operator=(const Ptr&)=delete;
 T** put(){ if(p){p->Release();p=nullptr;} return &p;} T* operator->()const{return p;} operator T*()const{return p;} T** operator&(){return put();}
};
namespace {
constexpr int rates[]={8000,11025,16000,22050,32000,44100,48000,88200,96000,176400,192000};
constexpr size_t kTaps=64,kPhases=256,kCenter=kTaps/2;
struct Recorder {
 std::vector<float> queue; size_t capacity=0; int rate=0; std::wstring path;
 std::atomic<uint64_t> readFrame{0},writeFrame{0},dropped{0};
 std::atomic<bool> accepting{true},producerBusy{false}; std::atomic<RecordState> state{RecordState::Starting};
 std::thread writer;
};
std::atomic<RecordState> gLastRecordState{RecordState::Idle};
std::atomic<uint64_t> gLastDropped{0};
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
 HANDLE inEvent=nullptr,outEvent=nullptr,stopEvent=nullptr; std::thread worker;
 int inputRate=0,outputRate=0,bufferMs=10; UINT32 inFrames=0,outFrames=0; REFERENCE_TIME inLatency=0,outLatency=0;std::vector<float> resampleTable;
 std::atomic<Recorder*> recorder{nullptr}; Recorder* currentRecorder=nullptr; std::vector<std::unique_ptr<Recorder>> recorders;
 ~Runtime(){if(inEvent)CloseHandle(inEvent);if(outEvent)CloseHandle(outEvent);if(stopEvent)CloseHandle(stopEvent);}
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
void WriterMain(Recorder* rec){
 HANDLE file=CreateFileW(rec->path.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
 if(file==INVALID_HANDLE_VALUE){rec->accepting=false;rec->state=RecordState::Failed;return;}
 BYTE header[44]{};bool okay=WriteAll(file,header,sizeof(header));uint32_t dataBytes=0;float chunk[4096*2];
 if(!okay){rec->accepting=false;rec->state=RecordState::Failed;}
 else rec->state=RecordState::Recording;
 const uint64_t maxData=((uint64_t)UINT32_MAX-36)&~7ULL;
 while(okay){
  uint64_t rd=rec->readFrame.load(std::memory_order_relaxed),wr=rec->writeFrame.load(std::memory_order_acquire);
  if(rd<wr){size_t n=(size_t)std::min<uint64_t>(4096,wr-rd);uint64_t remain=(maxData-dataBytes)/8;
   if(n>remain)n=(size_t)remain;
   if(!n){rec->accepting=false;rec->state=RecordState::Limit;break;}
   for(size_t i=0;i<n;i++){size_t slot=(size_t)((rd+i)%rec->capacity);chunk[i*2]=rec->queue[slot*2];chunk[i*2+1]=rec->queue[slot*2+1];}
   rec->readFrame.store(rd+n,std::memory_order_release);
   DWORD bytes=(DWORD)(n*8);okay=WriteAll(file,chunk,bytes);if(!okay){rec->accepting=false;rec->state=RecordState::Failed;break;}dataBytes+=bytes;
   if(dataBytes>=maxData){rec->accepting=false;rec->state=RecordState::Limit;break;}
  }else if(!rec->accepting.load(std::memory_order_acquire)&&!rec->producerBusy.load(std::memory_order_acquire))break;
  else Sleep(3);
 }
 if(okay){
  // WAV header fields are finalized only on this writer thread.
  BYTE h[44]{};memcpy(h,"RIFF",4);PutU32(h+4,36+dataBytes);memcpy(h+8,"WAVEfmt ",8);PutU32(h+16,16);PutU16(h+20,3);PutU16(h+22,2);PutU32(h+24,(uint32_t)rec->rate);PutU32(h+28,(uint32_t)rec->rate*8);PutU16(h+32,8);PutU16(h+34,32);memcpy(h+36,"data",4);PutU32(h+40,dataBytes);
  LARGE_INTEGER zero{};okay=SetFilePointerEx(file,zero,nullptr,FILE_BEGIN)&&WriteAll(file,h,sizeof(h))&&FlushFileBuffers(file);
  if(!okay)rec->state=RecordState::Failed;
  else if(rec->state!=RecordState::Limit)rec->state=rec->dropped.load()?RecordState::Dropped:RecordState::Complete;
 }
 CloseHandle(file);
}
void QueueRecording(Runtime* r,const float* src,UINT32 frames,bool silent){
 Recorder* rec=r->recorder.load(std::memory_order_acquire);if(!rec||!rec->accepting.load(std::memory_order_acquire))return;
 rec->producerBusy.store(true,std::memory_order_release);
 if(rec->accepting.load(std::memory_order_acquire)){
  uint64_t wr=rec->writeFrame.load(std::memory_order_relaxed),rd=rec->readFrame.load(std::memory_order_acquire);
  size_t freeFrames=rec->capacity-(size_t)std::min<uint64_t>(rec->capacity,wr-rd);size_t n=std::min<size_t>(frames,freeFrames);
  for(size_t i=0;i<n;i++){size_t slot=(size_t)((wr+i)%rec->capacity);rec->queue[slot*2]=silent?0.0f:src[i*2];rec->queue[slot*2+1]=silent?0.0f:src[i*2+1];}
  rec->writeFrame.store(wr+n,std::memory_order_release);if(n<frames)rec->dropped.fetch_add(frames-n,std::memory_order_relaxed);
 }
 rec->producerBusy.store(false,std::memory_order_release);
}
void Worker(Runtime* r){
 HRESULT init=CoInitializeEx(nullptr,COINIT_MULTITHREADED); (void)init;
 HANDLE handles[]={r->stopEvent,r->inEvent,r->outEvent}; constexpr size_t cap=16384;
 float* ring=new(std::nothrow) float[cap*2]; if(!ring){gRunning=false;if(init==S_OK||init==S_FALSE)CoUninitialize();return;}
 double rd=0.0; uint64_t wr=0; bool failed=false;
 while(gRunning.load(std::memory_order_relaxed)){
  DWORD w=WaitForMultipleObjects(3,handles,FALSE,1000); if(w==WAIT_OBJECT_0)break;
  if(w==WAIT_FAILED||w==WAIT_TIMEOUT) {if(w==WAIT_FAILED)failed=true; if(failed)break; continue;}
  if(w==WAIT_OBJECT_0+1){
   UINT32 packets=0; if(FAILED(r->capture->GetNextPacketSize(&packets))){failed=true;break;}
   while(packets){BYTE* data=nullptr;UINT32 frames=0;DWORD flags=0; if(FAILED(r->capture->GetBuffer(&data,&frames,&flags,nullptr,nullptr))){failed=true;break;}
    const float* src=(const float*)data;QueueRecording(r,src,frames,(flags&AUDCLNT_BUFFERFLAGS_SILENT)!=0);
     for(UINT32 i=0;i<frames;i++) {uint64_t next=wr+1;uint64_t oldest=rd>(double)kCenter?(uint64_t)rd-kCenter:0;if(next-oldest<cap){float l=0,rr=0;if(!(flags&AUDCLNT_BUFFERFLAGS_SILENT)){l=src[i*2];rr=src[i*2+1];}ring[(wr%cap)*2]=l;ring[(wr%cap)*2+1]=rr;wr=next;} }
    if(FAILED(r->capture->ReleaseBuffer(frames))){failed=true;break;} if(FAILED(r->capture->GetNextPacketSize(&packets))){failed=true;break;}
   }
   if(failed)break;
  }
  if(w==WAIT_OBJECT_0+2){
   UINT32 padding=0;if(FAILED(r->outClient->GetCurrentPadding(&padding))){failed=true;break;} UINT32 avail=r->outFrames-padding;
   if(avail){BYTE* dst=nullptr;if(FAILED(r->render->GetBuffer(avail,&dst))){failed=true;break;} float* out=(float*)dst;
     const double target=std::max(128.0,r->inputRate*r->bufferMs/1000.0+(r->inputRate==r->outputRate?0.0:(double)kCenter));const double nominalStep=(double)r->inputRate/r->outputRate;
    for(UINT32 i=0;i<avail;i++){
      if(r->inputRate==r->outputRate){
       if(rd+1.0<wr){uint64_t a=(uint64_t)rd,b=a+1;double frac=rd-a;float l0=ring[(a%cap)*2],r0=ring[(a%cap)*2+1],l1=ring[(b%cap)*2],r1=ring[(b%cap)*2+1];out[i*2]=(float)(l0+(l1-l0)*frac);out[i*2+1]=(float)(r0+(r1-r0)*frac);double fill=(double)wr-rd;double correction=std::clamp((fill-target)*0.000001,-0.001,0.001);rd+=1.0+correction;}else{out[i*2]=0;out[i*2+1]=0;}
      }else if(rd+kCenter+1.0<wr){
       uint64_t base=(uint64_t)rd;double frac=rd-base;size_t phase=(size_t)(frac*kPhases);double phaseFrac=frac*kPhases-phase;const float* c0=r->resampleTable.data()+phase*kTaps;const float* c1=c0+kTaps;double left=0,right=0;
       for(size_t t=0;t<kTaps;t++){int64_t index=(int64_t)base+(int64_t)t-(int64_t)kCenter;float sl=0,sr=0;if(index>=0){size_t slot=(size_t)((uint64_t)index%cap);sl=ring[slot*2];sr=ring[slot*2+1];}double coeff=c0[t]+(c1[t]-c0[t])*phaseFrac;left+=sl*coeff;right+=sr*coeff;}
       out[i*2]=(float)left;out[i*2+1]=(float)right;double fill=(double)wr-rd;double correction=std::clamp((fill-target)*0.000001,-0.001,0.001);rd+=nominalStep*(1.0+correction);
      }else{out[i*2]=0;out[i*2+1]=0;}
    }
    if(FAILED(r->render->ReleaseBuffer(avail,0))){failed=true;break;}
   }
  }
 }
 delete[] ring; gRunning=false; if(init==S_OK||init==S_FALSE)CoUninitialize();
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
 StopRoute();gLastRecordState=RecordState::Idle;gLastDropped=0;auto r=std::make_unique<Runtime>();r->bufferMs=bufferMs;Ptr<IMMDevice> id,od;
 if(!OpenClient(inputId,r->inClient,id,error)||!OpenClient(outputId,r->outClient,od,error))return false;
 int commonRate=SelectCommonRate(r->inClient,r->outClient);
 if(allowResampling){r->inputRate=SelectRate(r->inClient);r->outputRate=SelectRate(r->outClient);if(!r->inputRate||!r->outputRate){error=L"Mindestens ein Gerat akzeptiert kein getestetes Float32-Stereoformat.";return false;}}
 else {if(!commonRate){error=L"Resampling ist ausgeschaltet und die Gerate haben keine gemeinsame WASAPI-Rate. Aktiviere die optionale Sampleratenumwandlung.";return false;}r->inputRate=r->outputRate=commonRate;}
 if(!PrepareResampler(*r)){error=L"Resampler konnte nicht vorbereitet werden.";return false;}
 auto inFmt=MakeFormat(r->inputRate),outFmt=MakeFormat(r->outputRate);REFERENCE_TIME duration=std::max<REFERENCE_TIME>(10000,bufferMs*10000LL);
 r->inEvent=CreateEventW(nullptr,FALSE,FALSE,nullptr);r->outEvent=CreateEventW(nullptr,FALSE,FALSE,nullptr);r->stopEvent=CreateEventW(nullptr,TRUE,FALSE,nullptr);
 if(!r->inEvent||!r->outEvent||!r->stopEvent){error=L"Audioereignisse konnten nicht angelegt werden.";return false;}
 DWORD flags=AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
 HRESULT h=r->inClient->Initialize(AUDCLNT_SHAREMODE_SHARED,flags,duration,0,&inFmt.Format,nullptr);if(FAILED(h)){error=L"Eingangsstream konnte nicht gestartet werden (HRESULT "+std::to_wstring((unsigned)h)+L").";return false;}
 h=r->outClient->Initialize(AUDCLNT_SHAREMODE_SHARED,flags,duration,0,&outFmt.Format,nullptr);if(FAILED(h)){error=L"Ausgangsstream konnte nicht gestartet werden (HRESULT "+std::to_wstring((unsigned)h)+L").";return false;}
 h=r->inClient->SetEventHandle(r->inEvent);if(FAILED(h)){error=L"Aufnahme-Ereignis konnte nicht eingerichtet werden.";return false;}
 h=r->outClient->SetEventHandle(r->outEvent);if(FAILED(h)){error=L"Wiedergabe-Ereignis konnte nicht eingerichtet werden.";return false;}
 h=r->inClient->GetService(__uuidof(IAudioCaptureClient),(void**)r->capture.put());if(FAILED(h)){error=L"WASAPI-Aufnahmepuffer ist nicht verfugbar.";return false;}
 h=r->outClient->GetService(__uuidof(IAudioRenderClient),(void**)r->render.put());if(FAILED(h)){error=L"WASAPI-Wiedergabepuffer ist nicht verfugbar.";return false;}
 h=r->outClient->GetBufferSize(&r->outFrames);if(FAILED(h)||!r->outFrames){error=L"WASAPI-Puffergröße konnte nicht ermittelt werden.";return false;}
 h=r->inClient->GetBufferSize(&r->inFrames);if(FAILED(h)){error=L"Aufnahmepuffergröße konnte nicht ermittelt werden.";return false;}
 r->inClient->GetStreamLatency(&r->inLatency);r->outClient->GetStreamLatency(&r->outLatency);
 BYTE* initial=nullptr;h=r->render->GetBuffer(r->outFrames,&initial);if(FAILED(h)){error=L"Wiedergabepuffer konnte nicht vorbereitet werden.";return false;}
 h=r->render->ReleaseBuffer(r->outFrames,AUDCLNT_BUFFERFLAGS_SILENT);if(FAILED(h)){error=L"Wiedergabepuffer konnte nicht freigegeben werden.";return false;}
 h=r->outClient->Start();if(FAILED(h)){error=L"Wiedergabe konnte nicht starten.";return false;}h=r->inClient->Start();if(FAILED(h)){r->outClient->Stop();error=L"Aufnahme konnte nicht starten.";return false;}
 gRunning=true;r->worker=std::thread(Worker,r.get());std::wstringstream s;s<<L"Aktiv · WASAPI Shared · Float32 Stereo · Eingang "<<r->inputRate<<L" Hz -> Ausgang "<<r->outputRate<<L" Hz"<<(r->inputRate==r->outputRate?L" (gleiche Rate)":L" (Resampling aktiv)")<<L" · angefordert "<<bufferMs<<L" ms · Puffer Capture/Render "<<r->inFrames<<L"/"<<r->outFrames<<L" Frames ("<<(1000.0*r->inFrames/r->inputRate)<<L"/"<<(1000.0*r->outFrames/r->outputRate)<<L" ms) · WASAPI-Latenz gemeldet "<<(r->inLatency/10000.0)<<L"/"<<(r->outLatency/10000.0)<<L" ms";status=s.str();g=std::move(r);return true;
}void StopRoute(){if(!g)return;
 if(g->currentRecorder){auto st=g->currentRecorder->state.load();if(st==RecordState::Starting||st==RecordState::Recording)g->currentRecorder->state=RecordState::Stopping;g->currentRecorder->accepting=false;}
 gRunning=false;SetEvent(g->stopEvent);if(g->worker.joinable())g->worker.join();
 for(auto& rec:g->recorders){rec->accepting=false;if(rec->writer.joinable())rec->writer.join();}
 if(g->currentRecorder){gLastRecordState=g->currentRecorder->state.load();gLastDropped=g->currentRecorder->dropped.load();}
 g->inClient->Stop();g->outClient->Stop();g.reset();}
bool RouteRunning(){return gRunning.load();}
bool StartRecording(const std::wstring& path,std::wstring& error){
 if(!g||!gRunning){error=L"Starte zuerst die Audioverbindung.";return false;}
 if(g->currentRecorder){auto st=g->currentRecorder->state.load();if(st==RecordState::Starting||st==RecordState::Recording||st==RecordState::Stopping){error=L"Eine Aufnahme läuft bereits oder wird gerade abgeschlossen.";return false;}}
 try{
  auto rec=std::make_unique<Recorder>();rec->rate=g->inputRate;rec->path=path;rec->capacity=(size_t)g->inputRate*10;rec->queue.resize(rec->capacity*2);
  Recorder* ptr=rec.get();g->recorders.push_back(std::move(rec));ptr->writer=std::thread(WriterMain,ptr);g->currentRecorder=ptr;g->recorder.store(ptr,std::memory_order_release);gLastRecordState=RecordState::Starting;gLastDropped=0;return true;
 }catch(...){error=L"Aufnahme konnte nicht vorbereitet werden (Speicher oder Thread nicht verfügbar).";return false;}
}
void StopRecording(){if(!g||!g->currentRecorder)return;auto* r=g->currentRecorder;auto st=r->state.load();if(st==RecordState::Starting||st==RecordState::Recording){r->state=RecordState::Stopping;r->accepting=false;}}
RecordState GetRecordState(){return g&&g->currentRecorder?g->currentRecorder->state.load():gLastRecordState.load();}
uint64_t GetRecordDroppedFrames(){return g&&g->currentRecorder?g->currentRecorder->dropped.load():gLastDropped.load();}
