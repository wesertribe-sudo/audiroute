#include "audio.h"
#include <commctrl.h>
#include <dbt.h>
#include <objbase.h>
#include <commdlg.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cwchar>
#include <string>
#include <vector>

namespace {
constexpr int ID_IN=1001,ID_OUT=1002,ID_REFRESH=1003,ID_START=1004,ID_STOP=1005,ID_INFO=1006,ID_BUFFER=1007,ID_STATUS=1008,ID_RECORD=1009,ID_RESAMPLE=1010,ID_EQ_PLAY=1011,ID_EQ_RECORD=1012,ID_LIM_PLAY=1013,ID_LIM_RECORD=1014,ID_LIM_INPUT=1020,ID_LIM_THRESHOLD=1021,ID_LIM_CEILING=1022,ID_LIM_ATTACK=1023,ID_LIM_RELEASE=1024,ID_LIM_LOOKAHEAD=1025,ID_LIM_KNEE=1026,ID_LIM_OUTPUT=1027,ID_LIM_RATIO=1028;
HWND win,cin,cout,info,statusText,recordText,bufferBox,resampleCheck,startButton,stopButton,recordButton,eqCurve,eqInfo,eqDescription,meterDescription,eqPlayCheck,eqRecordCheck,limPlayCheck,limRecordCheck,limiterMeter,levelMeter,deviceGroup,statusGroup,eqGroup,limiterGroup,levelGroup;
HWND tooltips=nullptr;
HWND limSliders[9]{},limLabels[9]{};
HFONT uiFont=nullptr,headerFont=nullptr;HBRUSH appBrush=nullptr;
std::vector<AudioDevice> inputs,outputs;
std::wstring activeStatus;
int selectedEqBand=0,dragEqBand=-1;
enum LimIndex {LIM_INPUT,LIM_THRESHOLD,LIM_CEILING,LIM_ATTACK,LIM_RELEASE,LIM_LOOKAHEAD,LIM_KNEE,LIM_OUTPUT,LIM_RATIO};
int LimSliderId(int i){constexpr int ids[]={ID_LIM_INPUT,ID_LIM_THRESHOLD,ID_LIM_CEILING,ID_LIM_ATTACK,ID_LIM_RELEASE,ID_LIM_LOOKAHEAD,ID_LIM_KNEE,ID_LIM_OUTPUT,ID_LIM_RATIO};return ids[i];}
void UpdateLimiterUi(){LimiterSettings s=GetLimiterSettings();int values[]={int(std::lround(s.inputDb+12)),int(std::lround(s.thresholdDb+36)),int(std::lround(s.ceilingDb+12)),int(std::lround(s.attackMs*10)),int(std::lround(s.releaseMs)),int(std::lround(s.lookaheadMs*10)),int(std::lround(s.kneeDb*10)),int(std::lround(s.outputDb+12)),int(std::lround(s.ratio*10))};const wchar_t* names[]={L"Input gain",L"Threshold",L"Ceiling",L"Attack",L"Release",L"Lookahead",L"Soft knee",L"Output gain",L"Ratio"};for(int i=0;i<9;i++){if(limSliders[i])SendMessageW(limSliders[i],TBM_SETPOS,TRUE,values[i]);if(limLabels[i]){wchar_t text[80];switch(i){case LIM_INPUT:swprintf_s(text,L"%s  %.1f dB",names[i],s.inputDb);break;case LIM_THRESHOLD:swprintf_s(text,L"%s  %.1f dB",names[i],s.thresholdDb);break;case LIM_CEILING:swprintf_s(text,L"%s  %.1f dBFS",names[i],s.ceilingDb);break;case LIM_ATTACK:swprintf_s(text,L"%s  %.1f ms",names[i],s.attackMs);break;case LIM_RELEASE:swprintf_s(text,L"%s  %.0f ms",names[i],s.releaseMs);break;case LIM_LOOKAHEAD:swprintf_s(text,L"%s  %.1f ms",names[i],s.lookaheadMs);break;case LIM_KNEE:swprintf_s(text,L"%s  %.1f dB",names[i],s.kneeDb);break;case LIM_RATIO:swprintf_s(text,L"%s  %.1f:1",names[i],s.ratio);break;default:swprintf_s(text,L"%s  %.1f dB",names[i],s.outputDb);break;}SetWindowTextW(limLabels[i],text);}}}
void UpdateLimiterMeterUi(){if(!limiterMeter)return;bool playback=SendMessageW(limPlayCheck,BM_GETCHECK,0,0)==BST_CHECKED,recording=SendMessageW(limRecordCheck,BM_GETCHECK,0,0)==BST_CHECKED;wchar_t text[96]{};if(!playback&&!recording)swprintf_s(text,L"Limiter AUS · Standardwerte");else if(playback&&recording)swprintf_s(text,L"P AN %.1f dB · A AN %.1f dB",GetLimiterReduction(false),GetLimiterReduction(true));else if(playback)swprintf_s(text,L"P AN %.1f dB · A AUS",GetLimiterReduction(false));else swprintf_s(text,L"P AUS · A AN %.1f dB",GetLimiterReduction(true));SetWindowTextW(limiterMeter,text);}
void ReadLimiterSliders(){LimiterSettings s{};s.inputDb=(float)SendMessageW(limSliders[LIM_INPUT],TBM_GETPOS,0,0)-12.0f;s.thresholdDb=(float)SendMessageW(limSliders[LIM_THRESHOLD],TBM_GETPOS,0,0)-36.0f;s.ceilingDb=(float)SendMessageW(limSliders[LIM_CEILING],TBM_GETPOS,0,0)-12.0f;s.attackMs=(float)SendMessageW(limSliders[LIM_ATTACK],TBM_GETPOS,0,0)/10.0f;s.releaseMs=(float)SendMessageW(limSliders[LIM_RELEASE],TBM_GETPOS,0,0);s.lookaheadMs=(float)SendMessageW(limSliders[LIM_LOOKAHEAD],TBM_GETPOS,0,0)/10.0f;s.kneeDb=(float)SendMessageW(limSliders[LIM_KNEE],TBM_GETPOS,0,0)/10.0f;s.outputDb=(float)SendMessageW(limSliders[LIM_OUTPUT],TBM_GETPOS,0,0)-12.0f;s.ratio=(float)SendMessageW(limSliders[LIM_RATIO],TBM_GETPOS,0,0)/10.0f;SetLimiterSettings(s);UpdateLimiterUi();}
void Place(HWND control,int x,int y,int width,int height){if(control)SetWindowPos(control,nullptr,x,y,width,height,SWP_NOZORDER|SWP_NOACTIVATE);}
void AddToolTip(HWND control,const wchar_t* text){if(!tooltips||!control)return;TOOLINFOW ti{};ti.cbSize=sizeof(ti);ti.uFlags=TTF_IDISHWND;ti.hwnd=win;ti.uId=(UINT_PTR)control;ti.lpszText=const_cast<LPWSTR>(text);SendMessageW(tooltips,TTM_ADDTOOLW,0,(LPARAM)&ti);}
void RelayToolTipEvent(const MSG& msg){if(!tooltips)return;switch(msg.message){case WM_MOUSEMOVE:case WM_NCMOUSEMOVE:case WM_LBUTTONDOWN:case WM_LBUTTONUP:case WM_MBUTTONDOWN:case WM_MBUTTONUP:case WM_RBUTTONDOWN:case WM_RBUTTONUP:SendMessageW(tooltips,TTM_RELAYEVENT,0,(LPARAM)&msg);break;}}
void LayoutUi(HWND h){if(!cin)return;RECT rc{};GetClientRect(h,&rc);int width=std::max(1240,(int)rc.right),height=std::max(950,(int)rc.bottom);int leftW=(width-30)/2,rightX=leftW+20,rightW=width-rightX-10;int extra=std::max(0,height-961);int eqH=335+extra*45/100,limH=340+extra*35/100,eqY=68,limY=eqY+eqH+10,meterY=limY+limH+10,meterH=std::max(171,height-27-meterY);
 Place(deviceGroup,10,68,leftW,235);Place(statusGroup,10,314,leftW,std::max(620,height-341));Place(cin,22,106,leftW-34,250);Place(cout,22,165,leftW-34,250);Place(info,22,354,leftW-34,std::max(180,(314+std::max(620,height-341)-134)-362));Place(statusText,22,314+std::max(620,height-341)-134,leftW-34,42);Place(recordText,22,314+std::max(620,height-341)-85,leftW-34,65);int resampleWidth=std::max(180,leftW-340);Place(resampleCheck,316,208,resampleWidth,24);
 Place(eqGroup,rightX,eqY,rightW,eqH);Place(eqDescription,rightX+14,84,rightW-28,22);Place(eqPlayCheck,rightX+14,110,180,24);Place(eqRecordCheck,rightX+210,110,180,24);Place(eqInfo,rightX+14,136,rightW-34,20);Place(eqCurve,rightX+14,159,rightW-28,std::max(180,eqH-103));
 Place(limiterGroup,rightX,limY,rightW,limH);Place(limPlayCheck,rightX+14,limY+19,190,24);Place(limRecordCheck,rightX+210,limY+19,190,24);Place(limiterMeter,rightX+rightW-230,limY+21,216,22);int colW=(rightW-48)/2,xs[]={rightX+14,rightX+14+colW+20,rightX+14,rightX+14+colW+20,rightX+14,rightX+14+colW+20,rightX+14,rightX+14+colW+20,rightX+14};int rowPitch=std::max(52,(limH-80)/5),labelTop=limY+50;for(int i=0;i<9;i++){int row=i/2;if(i==8)row=4;Place(limLabels[i],xs[i],labelTop+row*rowPitch,colW,18);Place(limSliders[i],xs[i],labelTop+row*rowPitch+17,colW,28);}
 Place(levelGroup,rightX,meterY,rightW,meterH);Place(meterDescription,rightX+14,meterY+16,rightW-28,22);Place(levelMeter,rightX+14,meterY+38,rightW-28,std::max(123,meterH-48));}
void SetStatus(const std::wstring& s){SetWindowTextW(statusText,s.c_str());}
constexpr int EQ_LEFT=42,EQ_RIGHT=10,EQ_TOP=12,EQ_BOTTOM=24;
double EqFreqAt(int x,int width){double t=std::clamp((double)(x-EQ_LEFT)/std::max(1,width-EQ_LEFT-EQ_RIGHT),0.0,1.0);return 20.0*std::pow(1000.0,t);}
int EqXAt(float hz,int width){double t=std::log(std::clamp((double)hz,20.0,20000.0)/20.0)/std::log(1000.0);return EQ_LEFT+(int)std::lround(t*(width-EQ_LEFT-EQ_RIGHT));}
int EqYAt(float db,int height){double t=(18.0-std::clamp((double)db,-18.0,18.0))/36.0;return EQ_TOP+(int)std::lround(t*(height-EQ_TOP-EQ_BOTTOM));}
float EqGainAt(int y,int height){double t=std::clamp((double)(y-EQ_TOP)/std::max(1,height-EQ_TOP-EQ_BOTTOM),0.0,1.0);return (float)(18.0-36.0*t);}
void UpdateEqInfo(){if(!eqInfo)return;auto b=GetEqBand(selectedEqBand);std::wstring s=L"Band "+std::to_wstring(selectedEqBand+1)+L" · "+std::to_wstring((int)std::lround(b.frequency))+L" Hz · "+std::to_wstring(b.gainDb).substr(0,4)+L" dB · Q "+std::to_wstring(b.q).substr(0,4)+L" (Punkt ziehen; Mausrad = Bandbreite)";SetWindowTextW(eqInfo,s.c_str());if(eqCurve)InvalidateRect(eqCurve,nullptr,FALSE);}
LRESULT CALLBACK EqProc(HWND h,UINT m,WPARAM w,LPARAM l){
 switch(m){
 case WM_PAINT:{PAINTSTRUCT ps;HDC dc=BeginPaint(h,&ps);RECT rc;GetClientRect(h,&rc);HBRUSH bg=CreateSolidBrush(RGB(20,23,29));FillRect(dc,&rc,bg);DeleteObject(bg);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(165,175,190));int width=rc.right,height=rc.bottom,plotBottom=height-EQ_BOTTOM;
  HPEN grid=CreatePen(PS_SOLID,1,RGB(52,59,69)),old=(HPEN)SelectObject(dc,grid);
  for(float db=-18;db<=18;db+=6){int y=EqYAt(db,height);MoveToEx(dc,EQ_LEFT,y,nullptr);LineTo(dc,width-EQ_RIGHT,y);wchar_t label[16];swprintf_s(label,L"%.0f",db);TextOutW(dc,3,y-7,label,(int)wcslen(label));}
  const double ticks[]={20,50,100,200,500,1000,2000,5000,10000,20000};for(double f:ticks){int x=EqXAt((float)f,width);MoveToEx(dc,x,EQ_TOP,nullptr);LineTo(dc,x,plotBottom);wchar_t label[16];if(f>=1000)swprintf_s(label,L"%.0fk",f/1000);else swprintf_s(label,L"%.0f",f);TextOutW(dc,x-12,height-18,label,(int)wcslen(label));}
  SelectObject(dc,old);DeleteObject(grid);
  std::vector<POINT> pts;int span=std::max(1,width-EQ_LEFT-EQ_RIGHT);pts.reserve(span+1);int rate=GetEqDisplayRate();for(int x=EQ_LEFT;x<=width-EQ_RIGHT;x++){double f=EqFreqAt(x,width);pts.push_back({x,EqYAt(GetEqResponseDb((float)f,rate),height)});}HPEN curve=CreatePen(PS_SOLID,2,RGB(65,205,245));old=(HPEN)SelectObject(dc,curve);if(pts.size()>1)Polyline(dc,pts.data(),(int)pts.size());SelectObject(dc,old);DeleteObject(curve);
  for(int i=0;i<EQ_BAND_COUNT;i++){auto b=GetEqBand(i);int x=EqXAt(b.frequency,width),y=EqYAt(b.gainDb,height);COLORREF color=i==selectedEqBand?RGB(255,195,70):RGB(245,245,245);HPEN pen=CreatePen(PS_SOLID,2,color);HBRUSH brush=CreateSolidBrush(RGB(35,42,52));HPEN po=(HPEN)SelectObject(dc,pen);HBRUSH bo=(HBRUSH)SelectObject(dc,brush);Ellipse(dc,x-6,y-6,x+7,y+7);SelectObject(dc,po);SelectObject(dc,bo);DeleteObject(pen);DeleteObject(brush);}
  EndPaint(h,&ps);return 0;}
 case WM_LBUTTONDOWN:{int x=GET_X_LPARAM(l),y=GET_Y_LPARAM(l),width=0;RECT rc;GetClientRect(h,&rc);width=rc.right;int best=-1,bestDist=15*15;for(int i=0;i<EQ_BAND_COUNT;i++){auto b=GetEqBand(i);int dx=x-EqXAt(b.frequency,width),dy=y-EqYAt(b.gainDb,rc.bottom),d=dx*dx+dy*dy;if(d<bestDist){best=i;bestDist=d;}}if(best>=0){selectedEqBand=best;dragEqBand=best;SetCapture(h);UpdateEqInfo();}return 0;}
 case WM_MOUSEMOVE:if(dragEqBand>=0){RECT rc;GetClientRect(h,&rc);auto b=GetEqBand(dragEqBand);b.frequency=(float)EqFreqAt(GET_X_LPARAM(l),rc.right);b.gainDb=EqGainAt(GET_Y_LPARAM(l),rc.bottom);SetEqBand(dragEqBand,b);UpdateEqInfo();}return 0;
 case WM_LBUTTONUP:if(dragEqBand>=0){dragEqBand=-1;ReleaseCapture();}return 0;
 case WM_MOUSEWHEEL:{auto b=GetEqBand(selectedEqBand);double step=std::pow(1.12,(double)GET_WHEEL_DELTA_WPARAM(w)/WHEEL_DELTA);b.q=(float)std::clamp((double)b.q*step,0.3,10.0);SetEqBand(selectedEqBand,b);UpdateEqInfo();return 0;}
 }return DefWindowProcW(h,m,w,l);
}
LRESULT CALLBACK MeterProc(HWND h,UINT m,WPARAM w,LPARAM l){
 struct View{float peak[4]{-120,-120,-120,-120};float rms[4]{-120,-120,-120,-120};ULONGLONG last=0;};static View v;
 if(m==WM_CREATE){SetTimer(h,1,33,nullptr);return 0;}
 if(m==WM_TIMER){StereoLevel in=GetInputLevel(),out=GetOutputLevel();float p[]={in.peakLeftDb,in.peakRightDb,out.peakLeftDb,out.peakRightDb};float r[]={in.rmsLeftDb,in.rmsRightDb,out.rmsLeftDb,out.rmsRightDb};ULONGLONG now=GetTickCount64();double dt=v.last?std::clamp((double)(now-v.last)/1000.0,0.0,0.25):0.033;v.last=now;for(int i=0;i<4;i++){if(p[i]>v.peak[i])v.peak[i]=p[i];else v.peak[i]=std::max(p[i],v.peak[i]-(float)(24.0*dt));v.rms[i]+=(r[i]-v.rms[i])*(r[i]>v.rms[i]?0.45f:0.14f);}InvalidateRect(h,nullptr,FALSE);return 0;}
 if(m==WM_PAINT){PAINTSTRUCT ps;HDC dc=BeginPaint(h,&ps);RECT rc{};GetClientRect(h,&rc);HBRUSH bg=CreateSolidBrush(RGB(24,28,34));FillRect(dc,&rc,bg);DeleteObject(bg);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(218,225,235));const wchar_t* labels[]={L"IN L",L"IN R",L"OUT L",L"OUT R"};int rowHeight=std::max(28,(int)rc.bottom/4),barX=300,barW=std::max(60,(int)rc.right-barX-8);for(int i=0;i<4;i++){int y=i*rowHeight;wchar_t text[100];swprintf_s(text,L"%s   PK %5.1f dBFS    RMS %5.1f dBFS",labels[i],v.peak[i],v.rms[i]);TextOutW(dc,4,y+2,text,(int)wcslen(text));int by=y+rowHeight-11;RECT track{barX,by,barX+barW,by+9};HBRUSH dark=CreateSolidBrush(RGB(49,56,66));FillRect(dc,&track,dark);DeleteObject(dark);float level=std::clamp((v.peak[i]+60.0f)/60.0f,0.0f,1.0f);int end=barX+(int)std::lround(level*barW);auto fill=[&](int a,int b,COLORREF c){if(b<=a)return;RECT q{a,by,b,by+9};HBRUSH brush=CreateSolidBrush(c);FillRect(dc,&q,brush);DeleteObject(brush);};int x12=barX+(int)(barW*0.8),x3=barX+(int)(barW*0.95);fill(barX,std::min(end,x12),RGB(55,190,115));fill(std::max(barX,x12),std::min(end,x3),RGB(238,190,55));fill(std::max(barX,x3),end,RGB(235,78,72));if(i==1){HPEN pen=CreatePen(PS_SOLID,1,RGB(77,88,102));HPEN old=(HPEN)SelectObject(dc,pen);MoveToEx(dc,2,y+rowHeight,nullptr);LineTo(dc,(int)rc.right-2,y+rowHeight);SelectObject(dc,old);DeleteObject(pen);}}EndPaint(h,&ps);return 0;}
 if(m==WM_DESTROY)KillTimer(h,1);return DefWindowProcW(h,m,w,l);
}
BOOL CALLBACK ApplyUiFont(HWND child,LPARAM font){SendMessageW(child,WM_SETFONT,(WPARAM)font,TRUE);return TRUE;}
void UpdateRecordingUi(){
 if(!recordButton)return;RecordState s=GetRecordState();bool active=RouteRunning();std::wstring label,button;
 auto appendProgress=[&](){int rate=GetRecordSampleRate();uint64_t seconds=rate>0?GetRecordFrames()/(uint64_t)rate:0;uint64_t hours=seconds/3600,minutes=(seconds/60)%60,secs=seconds%60;auto two=[](uint64_t n){return n<10?L"0"+std::to_wstring(n):std::to_wstring(n);};label+=L"\r\nDauer "+two(hours)+L":"+two(minutes)+L":"+two(secs)+L" · Segmente "+std::to_wstring(GetRecordSegmentCount());};
 auto appendCaptureFlags=[&](){uint64_t discontinuities=GetRecordDiscontinuities(),timestampErrors=GetRecordTimestampErrors();if(discontinuities)label+=L" · WASAPI-Unterbrechungen: "+std::to_wstring(discontinuities);if(timestampErrors)label+=L" · Zeitstempelfehler: "+std::to_wstring(timestampErrors);};
 switch(s){
 case RecordState::Starting:label=L"Aufnahme wird vorbereitet …";button=L"Aufnahme stoppen";break;
 case RecordState::Recording:{uint64_t dropped=GetRecordDroppedFrames();label=L"Aufnahme aktiv · Float32 WAV-Segmente";appendProgress();if(dropped)label+=L"\r\nQueue-Verluste: "+std::to_wstring(dropped)+L" Frames";appendCaptureFlags();button=L"Aufnahme stoppen";break;}
 case RecordState::Stopping:label=L"Aufnahme wird gespeichert …";button=L"Bitte warten …";break;
 case RecordState::Complete:label=L"Aufnahme abgeschlossen · "+std::to_wstring(GetRecordSegmentCount())+L" WAV-Segmente";appendProgress();appendCaptureFlags();button=L"Neue Aufnahme …";break;
 case RecordState::Dropped:label=L"Aufnahme gespeichert · Queue-Verluste: "+std::to_wstring(GetRecordDroppedFrames())+L" Frames";appendProgress();appendCaptureFlags();button=L"Neue Aufnahme …";break;
 case RecordState::Failed:label=L"Aufnahmefehler · Segmentpfad, Datenträger oder Schreiben prüfen";appendProgress();button=L"Erneut aufnehmen …";break;
 default:label=L"Keine Aufnahme";button=L"Aufnahme …";break;
 }
 SetWindowTextW(recordText,label.c_str());SetWindowTextW(recordButton,button.c_str());EnableWindow(recordButton,active&&s!=RecordState::Stopping);
}
void ToggleRecording(){
 RecordState s=GetRecordState();if(s==RecordState::Starting||s==RecordState::Recording){StopRecording();UpdateRecordingUi();return;}if(s==RecordState::Stopping)return;
 if(!RouteRunning()){MessageBoxW(win,L"Starte zuerst die Audioverbindung.",L"Aufnahme",MB_ICONINFORMATION);return;}
 std::vector<wchar_t> filename(32768,L'\0');const std::wstring suggestion=L"Aufnahme_0001.wav";std::copy(suggestion.begin(),suggestion.end(),filename.begin());OPENFILENAMEW ofn{};ofn.lStructSize=sizeof(ofn);ofn.hwndOwner=win;ofn.lpstrTitle=L"Basisname für fortlaufende Float-WAV-Segmente auswählen";ofn.lpstrFilter=L"Float WAV-Segmente (32-Bit)\0*.wav\0Alle Dateien\0*.*\0\0";ofn.lpstrFile=filename.data();ofn.nMaxFile=(DWORD)filename.size();ofn.lpstrDefExt=L"wav";ofn.Flags=OFN_EXPLORER|OFN_PATHMUSTEXIST;
 if(!GetSaveFileNameW(&ofn))return;std::wstring error;if(!StartRecording(filename.data(),error)){MessageBoxW(win,error.c_str(),L"Aufnahme konnte nicht gestartet werden",MB_ICONERROR);}UpdateRecordingUi();
}
std::wstring Selected(HWND combo,const std::vector<AudioDevice>& d){int i=(int)SendMessageW(combo,CB_GETCURSEL,0,0);return i>=0&&(size_t)i<d.size()?d[i].id:L"";}
void UpdateInfo(){
 std::wstring id=Selected(cin,inputs);if(id.empty()){SetWindowTextW(info,L"Kein Audioeingang ausgewählt.");return;}
 DeviceFormatInfo f;std::wstring e;if(InspectDevice(id,f,e)){std::wstring s=L"Eingang · "+f.text+L"\r\nGeprüfte Shared-Formate (Rate · Kanäle · Sampleformat):\r\n"+f.capabilities;
  DeviceFormatInfo o;if(!outputs.empty()&&InspectDevice(Selected(cout,outputs),o,e)){s+=L"\r\n\r\nAusgang · "+o.text+L"\r\nGeprüfte Shared-Formate (Rate · Kanäle · Sampleformat):\r\n"+o.capabilities;}SetWindowTextW(info,s.c_str());}else SetWindowTextW(info,e.c_str());
}
void Refresh(){
 StopRoute();activeStatus.clear();inputs.clear();outputs.clear();std::wstring e;EnumerateDevices(true,inputs,e);EnumerateDevices(false,outputs,e);
 SendMessageW(cin,CB_RESETCONTENT,0,0);SendMessageW(cout,CB_RESETCONTENT,0,0);
 for(auto& d:inputs)SendMessageW(cin,CB_ADDSTRING,0,(LPARAM)d.name.c_str());for(auto& d:outputs)SendMessageW(cout,CB_ADDSTRING,0,(LPARAM)d.name.c_str());
 if(!inputs.empty())SendMessageW(cin,CB_SETCURSEL,0,0);if(!outputs.empty())SendMessageW(cout,CB_SETCURSEL,0,0);
 UpdateInfo(); SetStatus(inputs.empty()||outputs.empty()?L"Kein aktives Aufnahme- oder Wiedergabegerät gefunden.":L"Bereit · Geräteauswahl unabhängig · Refresh nach Gerätewechsel");UpdateRecordingUi();
}
void Start(){auto i=Selected(cin,inputs),o=Selected(cout,outputs);if(i.empty()||o.empty()){MessageBoxW(win,L"Bitte einen Audioeingang und -ausgang auswählen.",L"Line Monitor",MB_ICONWARNING);return;}
 int sel=(int)SendMessageW(bufferBox,CB_GETCURSEL,0,0);int ms=sel==0?5:sel==1?10:20;bool resample=SendMessageW(resampleCheck,BM_GETCHECK,0,0)==BST_CHECKED;std::wstring s,e;if(StartRoute(i,o,ms,resample,s,e)){activeStatus=s;SetStatus(s);}else{activeStatus.clear();MessageBoxW(win,e.c_str(),L"Audio konnte nicht gestartet werden",MB_ICONERROR);SetStatus(L"Inaktiv · "+e);}UpdateRecordingUi();}
LRESULT CALLBACK Proc(HWND h,UINT m,WPARAM w,LPARAM l){switch(m){case WM_CREATE:{win=h;
  auto label=[&](const wchar_t*t,int x,int y,int width){return CreateWindowW(L"STATIC",t,WS_CHILD|WS_VISIBLE,x,y,width,22,h,nullptr,nullptr,nullptr);};
  HWND titleText=CreateWindowW(L"STATIC",L"AUDIO ROUTER",WS_CHILD|WS_VISIBLE|SS_LEFT,18,12,400,30,h,nullptr,nullptr,nullptr);
  CreateWindowW(L"STATIC",L"Eingang überwachen, formen und aufnehmen",WS_CHILD|WS_VISIBLE|SS_LEFT,20,43,500,20,h,nullptr,nullptr,nullptr);
  deviceGroup=CreateWindowW(L"BUTTON",L"GERÄTE UND ROUTING",WS_CHILD|WS_VISIBLE|BS_GROUPBOX,10,68,600,235,h,nullptr,nullptr,nullptr);
  label(L"Audioeingang · Mikrofon, Line-In oder Interface",22,84,560);cin=CreateWindowW(L"COMBOBOX",L"",WS_CHILD|WS_VISIBLE|CBS_DROPDOWNLIST|WS_VSCROLL,22,106,576,250,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_IN)),nullptr,nullptr);
  label(L"Audioausgang",22,143,300);cout=CreateWindowW(L"COMBOBOX",L"",WS_CHILD|WS_VISIBLE|CBS_DROPDOWNLIST|WS_VSCROLL,22,165,576,250,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_OUT)),nullptr,nullptr);
  CreateWindowW(L"BUTTON",L"Aktualisieren",WS_CHILD|WS_VISIBLE|BS_OWNERDRAW,22,205,118,30,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_REFRESH)),nullptr,nullptr);
  label(L"Puffer",154,211,55);bufferBox=CreateWindowW(L"COMBOBOX",L"",WS_CHILD|WS_VISIBLE|CBS_DROPDOWNLIST,207,205,95,140,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BUFFER)),nullptr,nullptr);
  for(auto t:{L"5 ms",L"10 ms",L"20 ms"})SendMessageW(bufferBox,CB_ADDSTRING,0,(LPARAM)t);SendMessageW(bufferBox,CB_SETCURSEL,1,0);
  resampleCheck=CreateWindowW(L"BUTTON",L"Abweichende Raten wandeln",WS_CHILD|WS_VISIBLE|BS_AUTOCHECKBOX,316,208,265,24,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_RESAMPLE)),nullptr,nullptr);SendMessageW(resampleCheck,BM_SETCHECK,BST_CHECKED,0);
  startButton=CreateWindowW(L"BUTTON",L"Start",WS_CHILD|WS_VISIBLE|BS_OWNERDRAW,22,251,112,38,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_START)),nullptr,nullptr);stopButton=CreateWindowW(L"BUTTON",L"Stopp",WS_CHILD|WS_VISIBLE|BS_OWNERDRAW,146,251,112,38,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_STOP)),nullptr,nullptr);recordButton=CreateWindowW(L"BUTTON",L"Aufnahme …",WS_CHILD|WS_VISIBLE|BS_OWNERDRAW,270,251,176,38,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_RECORD)),nullptr,nullptr);
  statusGroup=CreateWindowW(L"BUTTON",L"AUDIOFORMAT UND STATUS",WS_CHILD|WS_VISIBLE|BS_GROUPBOX,10,314,600,620,h,nullptr,nullptr,nullptr);
  label(L"Geräteformate · geprüfte Kombinationen",22,332,520);info=CreateWindowW(L"EDIT",L"",WS_CHILD|WS_VISIBLE|ES_MULTILINE|ES_READONLY|WS_VSCROLL,22,354,576,438,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_INFO)),nullptr,nullptr);
  statusText=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_LEFT,22,800,576,42,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_STATUS)),nullptr,nullptr);recordText=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_LEFT,22,849,576,65,h,nullptr,nullptr,nullptr);
  eqGroup=CreateWindowW(L"BUTTON",L"LIVE EQUALIZER",WS_CHILD|WS_VISIBLE|BS_GROUPBOX,620,68,634,335,h,nullptr,nullptr,nullptr);
  eqDescription=label(L"7 parametrische Bänder · Frequenz/Gain ziehen · Mausrad ändert Q",634,84,600);
  eqPlayCheck=CreateWindowW(L"BUTTON",L"EQ auf Wiedergabe",WS_CHILD|WS_VISIBLE|BS_AUTOCHECKBOX,634,110,180,24,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_EQ_PLAY)),nullptr,nullptr);
  eqRecordCheck=CreateWindowW(L"BUTTON",L"EQ auf Aufnahme",WS_CHILD|WS_VISIBLE|BS_AUTOCHECKBOX,830,110,180,24,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_EQ_RECORD)),nullptr,nullptr);
  eqInfo=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_LEFT,634,136,600,20,h,nullptr,nullptr,nullptr);
  eqCurve=CreateWindowW(L"AudioRouterEqCurve",L"",WS_CHILD|WS_VISIBLE,634,159,606,232,h,nullptr,GetModuleHandleW(nullptr),nullptr);
  limiterGroup=CreateWindowW(L"BUTTON",L"LIMITER · DYNAMIKBEARBEITUNG",WS_CHILD|WS_VISIBLE|BS_GROUPBOX,620,413,634,340,h,nullptr,nullptr,nullptr);
  limPlayCheck=CreateWindowW(L"BUTTON",L"Limiter auf Wiedergabe",WS_CHILD|WS_VISIBLE|BS_AUTOCHECKBOX,634,432,190,24,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_LIM_PLAY)),nullptr,nullptr);
  limRecordCheck=CreateWindowW(L"BUTTON",L"Limiter auf Aufnahme",WS_CHILD|WS_VISIBLE|BS_AUTOCHECKBOX,830,432,190,24,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_LIM_RECORD)),nullptr,nullptr);
  limiterMeter=CreateWindowW(L"STATIC",L"GR P/R 0.0 / 0.0 dB",WS_CHILD|WS_VISIBLE|SS_LEFT,1024,434,216,22,h,nullptr,nullptr,nullptr);
  const int sliderXs[]={634,940,634,940,634,940,634,940,634};const int labelYs[]={463,463,515,515,567,567,619,619,671};const int sliderYs[]={480,480,532,532,584,584,636,636,688};const int mins[]={0,0,0,0,10,0,0,0,20};const int maxs[]={30,36,12,200,500,100,120,24,200};
  for(int i=0;i<9;i++){limLabels[i]=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_LEFT,sliderXs[i],labelYs[i],296,18,h,nullptr,nullptr,nullptr);limSliders[i]=CreateWindowW(TRACKBAR_CLASSW,L"",WS_CHILD|WS_VISIBLE|TBS_HORZ|TBS_NOTICKS,sliderXs[i],sliderYs[i],296,28,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(LimSliderId(i))),nullptr,nullptr);SendMessageW(limSliders[i],TBM_SETRANGE,TRUE,MAKELONG(mins[i],maxs[i]));}
  levelGroup=CreateWindowW(L"BUTTON",L"PEGEL UND MASTERING",WS_CHILD|WS_VISIBLE|BS_GROUPBOX,620,763,634,171,h,nullptr,nullptr,nullptr);
  meterDescription=label(L"Stereo-Peak und paketgemittelter RMS-Pegel, dBFS (kein LUFS-Meter)",634,779,600);
  levelMeter=CreateWindowW(L"AudioRouterLevelMeter",L"",WS_CHILD|WS_VISIBLE,634,801,606,123,h,nullptr,GetModuleHandleW(nullptr),nullptr);
  tooltips=CreateWindowExW(WS_EX_TOPMOST,TOOLTIPS_CLASSW,nullptr,WS_POPUP|TTS_ALWAYSTIP|TTS_BALLOON,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,h,nullptr,GetModuleHandleW(nullptr),nullptr);
  if(tooltips){SendMessageW(tooltips,TTM_SETMAXTIPWIDTH,0,380);SendMessageW(tooltips,TTM_SETDELAYTIME,TTDT_INITIAL,450);SendMessageW(tooltips,TTM_ACTIVATE,TRUE,0);
   AddToolTip(cin,L"Audioquelle wählen. Line-In wird angezeigt, wenn Windows und der installierte Treiber ihn als Aufnahmegerät bereitstellen.");
   AddToolTip(cout,L"Wiedergabeziel unabhängig vom Eingang wählen. Im WASAPI-Shared-Modus kann Windows den Ton mit Discord und anderen Apps mischen.");
   AddToolTip(GetDlgItem(h,ID_REFRESH),L"Erfasst die aktuell aktiven Windows-Audioendpunkte erneut. Eine laufende Verbindung wird dabei beendet.");
   AddToolTip(bufferBox,L"Angeforderte Shared-Mode-Pufferdauer. Kleinere Werte können die Verzögerung verringern, erhöhen aber die Gefahr von Knacksern; Treiber können andere Puffer verwenden.");
   AddToolTip(resampleCheck,L"Erlaubt unterschiedliche, von den Geräten unterstützte Eingangs- und Ausgangsraten. Bei Bedarf wandelt ein 64-Tap-FIR-Filter um; das ist nicht bitperfekt. Ausgeschaltet wird eine gemeinsame Rate verlangt.");
   AddToolTip(startButton,L"Öffnet die gewählten Aufnahme- und Wiedergabegeräte und startet das Echtzeit-Routing.");
   AddToolTip(stopButton,L"Beendet die Audioverbindung. Eine aktive Aufnahme wird abgeschlossen und ihre WAV-Dateien finalisiert.");
   AddToolTip(recordButton,L"Startet oder beendet die Aufnahme als Float32-Stereo-WAV. Lange Aufnahmen werden im Hintergrund in nummerierte Dateien geteilt.");
   AddToolTip(eqPlayCheck,L"Wendet den parametrischen 7-Band-EQ nur auf den Wiedergabeweg an.");
   AddToolTip(eqRecordCheck,L"Wendet den parametrischen 7-Band-EQ auf die separat gespeicherte Aufnahmekopie an.");
   AddToolTip(eqCurve,L"Sieben parametrische Peaking-Filter. Punkte horizontal für Frequenz, vertikal für Gain ziehen; Mausrad über der Kurve ändert Q des ausgewählten Bands.");
   AddToolTip(limPlayCheck,L"Aktiviert den Limiter im Wiedergabeweg. Lookahead und Gain-Regelung können den Pegel verändern und zusätzliche Verzögerung erzeugen.");
   AddToolTip(limRecordCheck,L"Aktiviert den Limiter in der Aufnahmekopie. Die Einstellung ist unabhängig vom Limiter für die Wiedergabe.");
   AddToolTip(limiterMeter,L"Zeigt für Wiedergabe (P) und Aufnahme (A), ob der Limiter aktiv ist und die Gain Reduction. Beim Start sind beide Wege aus; Standardwerte: Input 0 dB, Threshold -6 dBFS, Ceiling -1 dBFS, Attack 1 ms, Release 100 ms, Lookahead 3 ms, Knee 3 dB, Output 0 dB, Ratio 20:1.");
   const wchar_t* tips[]={
    L"Input gain: Vorverstärkung vor der Pegelerkennung. Mehr Gain lässt den Limiter früher eingreifen und kann Übersteuerung erzeugen.",
    L"Threshold: Pegelschwelle in dBFS, ab der die Kompressionskennlinie reduziert. Ein niedrigerer Wert greift früher ein.",
    L"Ceiling: Harte Obergrenze für digitale Samplewerte am bearbeiteten Ausgang. Kein True-Peak-Limiter; Zwischen-Sample-Spitzen sind nicht garantiert begrenzt.",
    L"Attack: Zeitkonstante für das Absenken des Gains nach einer lauten Spitze. Kürzer schützt Transienten stärker, kann aber härter klingen.",
    L"Release: Zeit, in der sich die Gain-Reduktion nach dem Pegelabfall erholt. Zu kurze Zeiten können hörbares Pumpen verursachen.",
    L"Lookahead: Verzögert das bearbeitete Signal, damit der Detektor Spitzen vorab erkennt. Erhöht die Latenz dieses Limiter-Signalwegs.",
    L"Soft knee: Breite des weichen Übergangs um den Threshold. Höhere Werte machen den Einsatz der Kompression allmählicher.",
    L"Output gain: Pegeländerung nach der Gain-Reduktion. Zu viel Verstärkung kann das Ceiling erreichen und hörbar begrenzen.",
    L"Ratio: Stärke der Pegelreduktion oberhalb des Thresholds. Höhere Verhältnisse verhalten sich stärker wie ein Limiter."};
   for(int i=0;i<9;i++){AddToolTip(limLabels[i],tips[i]);AddToolTip(limSliders[i],tips[i]);}
   AddToolTip(levelMeter,L"Stereo-IN-Pegel vor Klangbearbeitung und OUT-Pegel nach Wiedergabe-EQ, Sampleratenumwandlung und Limiter. Peak und RMS in dBFS; kein LUFS- oder True-Peak-Meter.");
  }
  SetEqDestinations(false,false);ResetLimiterSettings();SendMessageW(limPlayCheck,BM_SETCHECK,BST_UNCHECKED,0);SendMessageW(limRecordCheck,BM_SETCHECK,BST_UNCHECKED,0);UpdateEqInfo();UpdateLimiterUi();UpdateLimiterMeterUi();Refresh();LayoutUi(h);EnumChildWindows(h,ApplyUiFont,(LPARAM)uiFont);SendMessageW(titleText,WM_SETFONT,(WPARAM)headerFont,TRUE);return 0;}
 case WM_COMMAND: switch(LOWORD(w)){case ID_REFRESH:Refresh();return 0;case ID_START:Start();return 0;case ID_STOP:StopRoute();activeStatus.clear();SetStatus(L"Inaktiv · gestoppt");UpdateRecordingUi();return 0;case ID_RECORD:ToggleRecording();return 0;case ID_EQ_PLAY:case ID_EQ_RECORD:SetEqDestinations(SendMessageW(eqPlayCheck,BM_GETCHECK,0,0)==BST_CHECKED,SendMessageW(eqRecordCheck,BM_GETCHECK,0,0)==BST_CHECKED);return 0;case ID_LIM_PLAY:case ID_LIM_RECORD:SetLimiterDestinations(SendMessageW(limPlayCheck,BM_GETCHECK,0,0)==BST_CHECKED,SendMessageW(limRecordCheck,BM_GETCHECK,0,0)==BST_CHECKED);return 0;case ID_IN:case ID_OUT:if(HIWORD(w)==CBN_SELCHANGE)UpdateInfo();return 0;}break;
 case WM_HSCROLL:ReadLimiterSliders();return 0;
 case WM_SIZE:LayoutUi(h);return 0;
 case WM_ERASEBKGND:{RECT rc;GetClientRect(h,&rc);FillRect((HDC)w,&rc,appBrush);return 1;}
 case WM_CTLCOLORSTATIC:case WM_CTLCOLORBTN:{HDC dc=(HDC)w;SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(34,45,62));return (LRESULT)appBrush;}
 case WM_CTLCOLOREDIT:{HDC dc=(HDC)w;SetBkColor(dc,RGB(255,255,255));SetTextColor(dc,RGB(35,45,60));return (LRESULT)GetStockObject(WHITE_BRUSH);}
 case WM_CTLCOLORLISTBOX:{HDC dc=(HDC)w;SetBkColor(dc,RGB(255,255,255));SetTextColor(dc,RGB(35,45,60));return (LRESULT)GetStockObject(WHITE_BRUSH);}
 case WM_DRAWITEM:{auto d=(DRAWITEMSTRUCT*)l;COLORREF fill=RGB(232,237,244),text=RGB(40,52,68);if(d->CtlID==ID_START){fill=RGB(37,99,235);text=RGB(255,255,255);}else if(d->CtlID==ID_RECORD){fill=RGB(15,118,110);text=RGB(255,255,255);}if(d->itemState&ODS_DISABLED){fill=RGB(220,224,230);text=RGB(125,132,142);}HBRUSH b=CreateSolidBrush(fill);HPEN p=CreatePen(PS_SOLID,1,fill);HBRUSH ob=(HBRUSH)SelectObject(d->hDC,b);HPEN op=(HPEN)SelectObject(d->hDC,p);RoundRect(d->hDC,d->rcItem.left+1,d->rcItem.top+1,d->rcItem.right-1,d->rcItem.bottom-1,8,8);SelectObject(d->hDC,ob);SelectObject(d->hDC,op);DeleteObject(b);DeleteObject(p);SetBkMode(d->hDC,TRANSPARENT);SetTextColor(d->hDC,text);wchar_t caption[128]{};GetWindowTextW(d->hwndItem,caption,128);DrawTextW(d->hDC,caption,-1,&d->rcItem,DT_CENTER|DT_VCENTER|DT_SINGLELINE);return TRUE;}
 case WM_DEVICECHANGE:if(w==DBT_DEVNODES_CHANGED){SetStatus(L"Geräteänderung erkannt · Aktualisieren drücken");}return 0;
   case WM_TIMER:if(w==1){if(!activeStatus.empty()&&!RouteRunning()){StopRoute();activeStatus.clear();SetStatus(L"Stream abgebrochen · Gerät getrennt oder WASAPI-Fehler; Aktualisieren und erneut auswählen.");}UpdateRecordingUi();UpdateLimiterMeterUi();}return 0;
 case WM_DESTROY:StopRoute();if(tooltips)DestroyWindow(tooltips);if(uiFont)DeleteObject(uiFont);if(headerFont)DeleteObject(headerFont);if(appBrush)DeleteObject(appBrush);PostQuitMessage(0);return 0;}return DefWindowProcW(h,m,w,l);}
}
int WINAPI wWinMain(HINSTANCE inst,HINSTANCE, PWSTR,int){
 CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);INITCOMMONCONTROLSEX c{sizeof(c),ICC_STANDARD_CLASSES|ICC_BAR_CLASSES|ICC_WIN95_CLASSES};InitCommonControlsEx(&c);
 uiFont=CreateFontW(-15,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH|FF_DONTCARE,L"Segoe UI");headerFont=CreateFontW(-25,0,0,0,FW_BOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH|FF_DONTCARE,L"Segoe UI");appBrush=CreateSolidBrush(RGB(245,247,251));
  WNDCLASSW eqwc{};eqwc.lpfnWndProc=EqProc;eqwc.hInstance=inst;eqwc.lpszClassName=L"AudioRouterEqCurve";eqwc.hCursor=LoadCursorW(nullptr,IDC_CROSS);eqwc.hbrBackground=(HBRUSH)(COLOR_WINDOW+1);RegisterClassW(&eqwc);
  WNDCLASSW mwc{};mwc.lpfnWndProc=MeterProc;mwc.hInstance=inst;mwc.lpszClassName=L"AudioRouterLevelMeter";mwc.hCursor=LoadCursorW(nullptr,IDC_ARROW);mwc.hbrBackground=(HBRUSH)(COLOR_WINDOW+1);RegisterClassW(&mwc);
 WNDCLASSW wc{};wc.lpfnWndProc=Proc;wc.hInstance=inst;wc.lpszClassName=L"LineMonitorWindow";wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.hbrBackground=appBrush;RegisterClassW(&wc);
   win=CreateWindowW(wc.lpszClassName,L"Audio Router · WASAPI",WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,CW_USEDEFAULT,1280,1000,nullptr,nullptr,inst,nullptr);SetTimer(win,1,500,nullptr);ShowWindow(win,SW_SHOWMAXIMIZED);
 MSG msg;while(GetMessageW(&msg,nullptr,0,0)>0){RelayToolTipEvent(msg);TranslateMessage(&msg);DispatchMessageW(&msg);}CoUninitialize();return (int)msg.wParam;
}
