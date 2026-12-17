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
HWND win,cin,cout,info,statusText,recordText,bufferBox,resampleCheck,startButton,stopButton,recordButton,eqCurve,eqInfo,eqPlayCheck,eqRecordCheck,limPlayCheck,limRecordCheck,limiterMeter;
HWND limSliders[9]{},limLabels[9]{};
HFONT uiFont=nullptr,headerFont=nullptr;HBRUSH appBrush=nullptr;
std::vector<AudioDevice> inputs,outputs;
std::wstring activeStatus;
int selectedEqBand=0,dragEqBand=-1;
int verticalScroll=0;constexpr int kContentHeight=1120;
enum LimIndex {LIM_INPUT,LIM_THRESHOLD,LIM_CEILING,LIM_ATTACK,LIM_RELEASE,LIM_LOOKAHEAD,LIM_KNEE,LIM_OUTPUT,LIM_RATIO};
int LimSliderId(int i){constexpr int ids[]={ID_LIM_INPUT,ID_LIM_THRESHOLD,ID_LIM_CEILING,ID_LIM_ATTACK,ID_LIM_RELEASE,ID_LIM_LOOKAHEAD,ID_LIM_KNEE,ID_LIM_OUTPUT,ID_LIM_RATIO};return ids[i];}
void UpdateLimiterUi(){LimiterSettings s=GetLimiterSettings();int values[]={int(std::lround(s.inputDb+12)),int(std::lround(s.thresholdDb+36)),int(std::lround(s.ceilingDb+12)),int(std::lround(s.attackMs*10)),int(std::lround(s.releaseMs)),int(std::lround(s.lookaheadMs*10)),int(std::lround(s.kneeDb*10)),int(std::lround(s.outputDb+12)),int(std::lround(s.ratio*10))};const wchar_t* names[]={L"Input gain",L"Threshold",L"Ceiling",L"Attack",L"Release",L"Lookahead",L"Soft knee",L"Output gain",L"Ratio"};for(int i=0;i<9;i++){if(limSliders[i])SendMessageW(limSliders[i],TBM_SETPOS,TRUE,values[i]);if(limLabels[i]){wchar_t text[80];switch(i){case LIM_INPUT:swprintf_s(text,L"%s  %.1f dB",names[i],s.inputDb);break;case LIM_THRESHOLD:swprintf_s(text,L"%s  %.1f dB",names[i],s.thresholdDb);break;case LIM_CEILING:swprintf_s(text,L"%s  %.1f dBFS",names[i],s.ceilingDb);break;case LIM_ATTACK:swprintf_s(text,L"%s  %.1f ms",names[i],s.attackMs);break;case LIM_RELEASE:swprintf_s(text,L"%s  %.0f ms",names[i],s.releaseMs);break;case LIM_LOOKAHEAD:swprintf_s(text,L"%s  %.1f ms",names[i],s.lookaheadMs);break;case LIM_KNEE:swprintf_s(text,L"%s  %.1f dB",names[i],s.kneeDb);break;case LIM_RATIO:swprintf_s(text,L"%s  %.1f:1",names[i],s.ratio);break;default:swprintf_s(text,L"%s  %.1f dB",names[i],s.outputDb);break;}SetWindowTextW(limLabels[i],text);}}}
void ReadLimiterSliders(){LimiterSettings s{};s.inputDb=(float)SendMessageW(limSliders[LIM_INPUT],TBM_GETPOS,0,0)-12.0f;s.thresholdDb=(float)SendMessageW(limSliders[LIM_THRESHOLD],TBM_GETPOS,0,0)-36.0f;s.ceilingDb=(float)SendMessageW(limSliders[LIM_CEILING],TBM_GETPOS,0,0)-12.0f;s.attackMs=(float)SendMessageW(limSliders[LIM_ATTACK],TBM_GETPOS,0,0)/10.0f;s.releaseMs=(float)SendMessageW(limSliders[LIM_RELEASE],TBM_GETPOS,0,0);s.lookaheadMs=(float)SendMessageW(limSliders[LIM_LOOKAHEAD],TBM_GETPOS,0,0)/10.0f;s.kneeDb=(float)SendMessageW(limSliders[LIM_KNEE],TBM_GETPOS,0,0)/10.0f;s.outputDb=(float)SendMessageW(limSliders[LIM_OUTPUT],TBM_GETPOS,0,0)-12.0f;s.ratio=(float)SendMessageW(limSliders[LIM_RATIO],TBM_GETPOS,0,0)/10.0f;SetLimiterSettings(s);UpdateLimiterUi();}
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
BOOL CALLBACK ApplyUiFont(HWND child,LPARAM font){SendMessageW(child,WM_SETFONT,(WPARAM)font,TRUE);return TRUE;}
void UpdateRecordingUi(){
 if(!recordButton)return;RecordState s=GetRecordState();bool active=RouteRunning();std::wstring label,button;
 switch(s){
 case RecordState::Starting:label=L"Aufnahme wird vorbereitet …";button=L"Aufnahme stoppen";break;
 case RecordState::Recording:{uint64_t dropped=GetRecordDroppedFrames();label=L"Aufnahme aktiv · Float32 WAV";if(dropped)label+=L" · verlorene Frames: "+std::to_wstring(dropped);button=L"Aufnahme stoppen";break;}
 case RecordState::Stopping:label=L"Aufnahme wird gespeichert …";button=L"Bitte warten …";break;
 case RecordState::Complete:label=L"Aufnahme gespeichert · kein Pufferverlust gemeldet";button=L"Neue Aufnahme …";break;
 case RecordState::Dropped:label=L"Aufnahme gespeichert · Sampleverlust: "+std::to_wstring(GetRecordDroppedFrames())+L" Frames";button=L"Neue Aufnahme …";break;
 case RecordState::Failed:label=L"Aufnahme fehlgeschlagen · Datei-/Datenträgerfehler";button=L"Erneut aufnehmen …";break;
 case RecordState::Limit:label=L"WAV-Größenlimit erreicht · Datei wurde abgeschlossen";button=L"Neue Aufnahme …";break;
 default:label=L"Keine Aufnahme";button=L"Aufnahme …";break;
 }
 SetWindowTextW(recordText,label.c_str());SetWindowTextW(recordButton,button.c_str());EnableWindow(recordButton,active&&s!=RecordState::Stopping);
}
void ToggleRecording(){
 RecordState s=GetRecordState();if(s==RecordState::Starting||s==RecordState::Recording){StopRecording();UpdateRecordingUi();return;}if(s==RecordState::Stopping)return;
 if(!RouteRunning()){MessageBoxW(win,L"Starte zuerst die Audioverbindung.",L"Aufnahme",MB_ICONINFORMATION);return;}
 std::vector<wchar_t> filename(32768,L'\0');OPENFILENAMEW ofn{};ofn.lStructSize=sizeof(ofn);ofn.hwndOwner=win;ofn.lpstrFilter=L"Float WAV (32-Bit)\0*.wav\0Alle Dateien\0*.*\0\0";ofn.lpstrFile=filename.data();ofn.nMaxFile=(DWORD)filename.size();ofn.lpstrDefExt=L"wav";ofn.Flags=OFN_EXPLORER|OFN_PATHMUSTEXIST|OFN_OVERWRITEPROMPT;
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
LRESULT CALLBACK Proc(HWND h,UINT m,WPARAM w,LPARAM l){switch(m){case WM_CREATE:{
  auto label=[&](const wchar_t*t,int x,int y,int width){CreateWindowW(L"STATIC",t,WS_CHILD|WS_VISIBLE,x,y,width,22,h,nullptr,nullptr,nullptr);};
  HWND titleText=CreateWindowW(L"STATIC",L"AUDIO ROUTER",WS_CHILD|WS_VISIBLE|SS_LEFT,18,12,400,30,h,nullptr,nullptr,nullptr);
  CreateWindowW(L"STATIC",L"Eingang überwachen, formen und aufnehmen",WS_CHILD|WS_VISIBLE|SS_LEFT,20,43,500,20,h,nullptr,nullptr,nullptr);
  CreateWindowW(L"BUTTON",L"GERÄTE",WS_CHILD|WS_VISIBLE|BS_GROUPBOX,10,66,688,184,h,nullptr,nullptr,nullptr);
  label(L"Audioeingang · Mikrofon, Line-In oder Interface",22,82,600);cin=CreateWindowW(L"COMBOBOX",L"",WS_CHILD|WS_VISIBLE|CBS_DROPDOWNLIST|WS_VSCROLL,22,105,660,250,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_IN)),nullptr,nullptr);
  label(L"Audioausgang",22,143,300);cout=CreateWindowW(L"COMBOBOX",L"",WS_CHILD|WS_VISIBLE|CBS_DROPDOWNLIST|WS_VSCROLL,22,166,660,250,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_OUT)),nullptr,nullptr);
  CreateWindowW(L"BUTTON",L"Aktualisieren",WS_CHILD|WS_VISIBLE|BS_OWNERDRAW,22,211,118,30,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_REFRESH)),nullptr,nullptr);
  label(L"Puffer",158,215,70);bufferBox=CreateWindowW(L"COMBOBOX",L"",WS_CHILD|WS_VISIBLE|CBS_DROPDOWNLIST,218,211,100,140,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BUFFER)),nullptr,nullptr);
  for(auto t:{L"5 ms",L"10 ms",L"20 ms"})SendMessageW(bufferBox,CB_ADDSTRING,0,(LPARAM)t);SendMessageW(bufferBox,CB_SETCURSEL,1,0);
  resampleCheck=CreateWindowW(L"BUTTON",L"Abweichende Raten wandeln",WS_CHILD|WS_VISIBLE|BS_AUTOCHECKBOX,332,213,220,26,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_RESAMPLE)),nullptr,nullptr);SendMessageW(resampleCheck,BM_SETCHECK,BST_CHECKED,0);
  startButton=CreateWindowW(L"BUTTON",L"Start",WS_CHILD|WS_VISIBLE|BS_OWNERDRAW,22,259,112,38,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_START)),nullptr,nullptr);stopButton=CreateWindowW(L"BUTTON",L"Stopp",WS_CHILD|WS_VISIBLE|BS_OWNERDRAW,146,259,112,38,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_STOP)),nullptr,nullptr);recordButton=CreateWindowW(L"BUTTON",L"Aufnahme …",WS_CHILD|WS_VISIBLE|BS_OWNERDRAW,270,259,176,38,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_RECORD)),nullptr,nullptr);
  CreateWindowW(L"BUTTON",L"AUDIOFORMAT UND STATUS",WS_CHILD|WS_VISIBLE|BS_GROUPBOX,10,307,688,180,h,nullptr,nullptr,nullptr);
  label(L"Geräteformate",22,323,260);info=CreateWindowW(L"EDIT",L"",WS_CHILD|WS_VISIBLE|ES_MULTILINE|ES_READONLY|WS_VSCROLL,22,346,660,104,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_INFO)),nullptr,nullptr);
  statusText=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_LEFT,22,453,660,20,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_STATUS)),nullptr,nullptr);recordText=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_LEFT,22,470,660,16,h,nullptr,nullptr,nullptr);
  CreateWindowW(L"BUTTON",L"LIVE EQUALIZER",WS_CHILD|WS_VISIBLE|BS_GROUPBOX,10,493,688,300,h,nullptr,nullptr,nullptr);
  label(L"7 parametrische Bänder · Punkt ziehen: Frequenz/Gain · Mausrad: Q",22,509,620);
  eqPlayCheck=CreateWindowW(L"BUTTON",L"EQ auf Wiedergabe",WS_CHILD|WS_VISIBLE|BS_AUTOCHECKBOX,22,534,180,24,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_EQ_PLAY)),nullptr,nullptr);
  eqRecordCheck=CreateWindowW(L"BUTTON",L"EQ auf Aufnahme",WS_CHILD|WS_VISIBLE|BS_AUTOCHECKBOX,216,534,180,24,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_EQ_RECORD)),nullptr,nullptr);
  eqInfo=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_LEFT,22,560,660,20,h,nullptr,nullptr,nullptr);
  eqCurve=CreateWindowW(L"AudioRouterEqCurve",L"",WS_CHILD|WS_VISIBLE,22,584,660,196,h,nullptr,GetModuleHandleW(nullptr),nullptr);
  CreateWindowW(L"BUTTON",L"LIMITER",WS_CHILD|WS_VISIBLE|BS_GROUPBOX,10,793,688,314,h,nullptr,nullptr,nullptr);
  limPlayCheck=CreateWindowW(L"BUTTON",L"Limiter auf Wiedergabe",WS_CHILD|WS_VISIBLE|BS_AUTOCHECKBOX,22,810,190,24,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_LIM_PLAY)),nullptr,nullptr);
  limRecordCheck=CreateWindowW(L"BUTTON",L"Limiter auf Aufnahme",WS_CHILD|WS_VISIBLE|BS_AUTOCHECKBOX,218,810,190,24,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_LIM_RECORD)),nullptr,nullptr);
  limiterMeter=CreateWindowW(L"STATIC",L"Limiter aus",WS_CHILD|WS_VISIBLE|SS_LEFT,424,812,260,20,h,nullptr,nullptr,nullptr);
  const int sliderXs[]={24,360,24,360,24,360,24,360,24};const int labelYs[]={841,841,893,893,945,945,997,997,1049};const int sliderYs[]={858,858,910,910,962,962,1014,1014,1066};const int mins[]={0,0,0,0,10,0,0,0,20};const int maxs[]={30,36,12,200,500,100,120,24,200};
  for(int i=0;i<9;i++){limLabels[i]=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_LEFT,sliderXs[i],labelYs[i],310,18,h,nullptr,nullptr,nullptr);limSliders[i]=CreateWindowW(TRACKBAR_CLASSW,L"",WS_CHILD|WS_VISIBLE|TBS_HORZ|TBS_NOTICKS,sliderXs[i],sliderYs[i],310,28,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(LimSliderId(i))),nullptr,nullptr);SendMessageW(limSliders[i],TBM_SETRANGE,TRUE,MAKELONG(mins[i],maxs[i]));}
  SetEqDestinations(false,false);SetLimiterDestinations(false,false);UpdateEqInfo();UpdateLimiterUi();Refresh();EnumChildWindows(h,ApplyUiFont,(LPARAM)uiFont);SendMessageW(titleText,WM_SETFONT,(WPARAM)headerFont,TRUE);return 0;}
 case WM_COMMAND: switch(LOWORD(w)){case ID_REFRESH:Refresh();return 0;case ID_START:Start();return 0;case ID_STOP:StopRoute();activeStatus.clear();SetStatus(L"Inaktiv · gestoppt");UpdateRecordingUi();return 0;case ID_RECORD:ToggleRecording();return 0;case ID_EQ_PLAY:case ID_EQ_RECORD:SetEqDestinations(SendMessageW(eqPlayCheck,BM_GETCHECK,0,0)==BST_CHECKED,SendMessageW(eqRecordCheck,BM_GETCHECK,0,0)==BST_CHECKED);return 0;case ID_LIM_PLAY:case ID_LIM_RECORD:SetLimiterDestinations(SendMessageW(limPlayCheck,BM_GETCHECK,0,0)==BST_CHECKED,SendMessageW(limRecordCheck,BM_GETCHECK,0,0)==BST_CHECKED);return 0;case ID_IN:case ID_OUT:if(HIWORD(w)==CBN_SELCHANGE)UpdateInfo();return 0;}break;
 case WM_HSCROLL:ReadLimiterSliders();return 0;
 case WM_SIZE:{RECT rc{};GetClientRect(h,&rc);SCROLLINFO si{sizeof(si),SIF_RANGE|SIF_PAGE|SIF_POS};si.nMin=0;si.nMax=kContentHeight-1;si.nPage=(UINT)std::max(0L,rc.bottom);int maxPos=std::max(0,kContentHeight-(int)si.nPage);verticalScroll=std::clamp(verticalScroll,0,maxPos);si.nPos=verticalScroll;SetScrollInfo(h,SB_VERT,&si,TRUE);return 0;}
 case WM_VSCROLL:{SCROLLINFO si{sizeof(si),SIF_ALL};GetScrollInfo(h,SB_VERT,&si);int old=verticalScroll;switch(LOWORD(w)){case SB_LINEUP:verticalScroll-=40;break;case SB_LINEDOWN:verticalScroll+=40;break;case SB_PAGEUP:verticalScroll-=(int)si.nPage;break;case SB_PAGEDOWN:verticalScroll+=(int)si.nPage;break;case SB_THUMBTRACK:verticalScroll=si.nTrackPos;break;case SB_TOP:verticalScroll=0;break;case SB_BOTTOM:verticalScroll=kContentHeight-(int)si.nPage;break;}verticalScroll=std::clamp(verticalScroll,0,std::max(0,kContentHeight-(int)si.nPage));if(old!=verticalScroll){ScrollWindowEx(h,0,old-verticalScroll,nullptr,nullptr,nullptr,nullptr,SW_SCROLLCHILDREN|SW_INVALIDATE);si.fMask=SIF_POS;si.nPos=verticalScroll;SetScrollInfo(h,SB_VERT,&si,TRUE);}return 0;}
 case WM_MOUSEWHEEL:{int lines=std::max(1,(int)(std::abs(GET_WHEEL_DELTA_WPARAM(w))/WHEEL_DELTA));for(int i=0;i<lines;i++)SendMessageW(h,WM_VSCROLL,GET_WHEEL_DELTA_WPARAM(w)>0?SB_LINEUP:SB_LINEDOWN,0);return 0;}
 case WM_ERASEBKGND:{RECT rc;GetClientRect(h,&rc);FillRect((HDC)w,&rc,appBrush);return 1;}
 case WM_CTLCOLORSTATIC:case WM_CTLCOLORBTN:{HDC dc=(HDC)w;SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(34,45,62));return (LRESULT)appBrush;}
 case WM_CTLCOLOREDIT:{HDC dc=(HDC)w;SetBkColor(dc,RGB(255,255,255));SetTextColor(dc,RGB(35,45,60));return (LRESULT)GetStockObject(WHITE_BRUSH);}
 case WM_CTLCOLORLISTBOX:{HDC dc=(HDC)w;SetBkColor(dc,RGB(255,255,255));SetTextColor(dc,RGB(35,45,60));return (LRESULT)GetStockObject(WHITE_BRUSH);}
 case WM_DRAWITEM:{auto d=(DRAWITEMSTRUCT*)l;COLORREF fill=RGB(232,237,244),text=RGB(40,52,68);if(d->CtlID==ID_START){fill=RGB(37,99,235);text=RGB(255,255,255);}else if(d->CtlID==ID_RECORD){fill=RGB(15,118,110);text=RGB(255,255,255);}if(d->itemState&ODS_DISABLED){fill=RGB(220,224,230);text=RGB(125,132,142);}HBRUSH b=CreateSolidBrush(fill);HPEN p=CreatePen(PS_SOLID,1,fill);HBRUSH ob=(HBRUSH)SelectObject(d->hDC,b);HPEN op=(HPEN)SelectObject(d->hDC,p);RoundRect(d->hDC,d->rcItem.left+1,d->rcItem.top+1,d->rcItem.right-1,d->rcItem.bottom-1,8,8);SelectObject(d->hDC,ob);SelectObject(d->hDC,op);DeleteObject(b);DeleteObject(p);SetBkMode(d->hDC,TRANSPARENT);SetTextColor(d->hDC,text);wchar_t caption[128]{};GetWindowTextW(d->hwndItem,caption,128);DrawTextW(d->hDC,caption,-1,&d->rcItem,DT_CENTER|DT_VCENTER|DT_SINGLELINE);return TRUE;}
 case WM_DEVICECHANGE:if(w==DBT_DEVNODES_CHANGED){SetStatus(L"Geräteänderung erkannt · Aktualisieren drücken");}return 0;
 case WM_TIMER:if(w==1){if(!activeStatus.empty()&&!RouteRunning()){StopRoute();activeStatus.clear();SetStatus(L"Stream abgebrochen · Gerät getrennt oder WASAPI-Fehler; Aktualisieren und erneut auswählen.");}UpdateRecordingUi();if(limiterMeter){if(!RouteRunning())SetWindowTextW(limiterMeter,L"Limiter bereit · 0 dB GR");else{wchar_t meter[128];swprintf_s(meter,L"GR Wiedergabe %.1f / Aufnahme %.1f dB",GetLimiterReduction(false),GetLimiterReduction(true));SetWindowTextW(limiterMeter,meter);}}}return 0;
 case WM_DESTROY:StopRoute();if(uiFont)DeleteObject(uiFont);if(headerFont)DeleteObject(headerFont);if(appBrush)DeleteObject(appBrush);PostQuitMessage(0);return 0;}return DefWindowProcW(h,m,w,l);}
}
int WINAPI wWinMain(HINSTANCE inst,HINSTANCE, PWSTR,int show){
 CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);INITCOMMONCONTROLSEX c{sizeof(c),ICC_STANDARD_CLASSES|ICC_BAR_CLASSES};InitCommonControlsEx(&c);
 uiFont=CreateFontW(-15,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH|FF_DONTCARE,L"Segoe UI");headerFont=CreateFontW(-25,0,0,0,FW_BOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH|FF_DONTCARE,L"Segoe UI");appBrush=CreateSolidBrush(RGB(245,247,251));
 WNDCLASSW eqwc{};eqwc.lpfnWndProc=EqProc;eqwc.hInstance=inst;eqwc.lpszClassName=L"AudioRouterEqCurve";eqwc.hCursor=LoadCursorW(nullptr,IDC_CROSS);eqwc.hbrBackground=(HBRUSH)(COLOR_WINDOW+1);RegisterClassW(&eqwc);
 WNDCLASSW wc{};wc.lpfnWndProc=Proc;wc.hInstance=inst;wc.lpszClassName=L"LineMonitorWindow";wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.hbrBackground=appBrush;RegisterClassW(&wc);
  win=CreateWindowW(wc.lpszClassName,L"Audio Router · WASAPI",WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX|WS_VSCROLL|WS_SIZEBOX|WS_MAXIMIZEBOX, CW_USEDEFAULT,CW_USEDEFAULT,740,900,nullptr,nullptr,inst,nullptr);SetTimer(win,1,500,nullptr);ShowWindow(win,show);
 MSG msg;while(GetMessageW(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}CoUninitialize();return (int)msg.wParam;
}
