#include "audio.h"
#include <commctrl.h>
#include <dbt.h>
#include <objbase.h>
#include <commdlg.h>
#include <string>
#include <vector>

namespace {
constexpr int ID_IN=1001,ID_OUT=1002,ID_REFRESH=1003,ID_START=1004,ID_STOP=1005,ID_INFO=1006,ID_BUFFER=1007,ID_STATUS=1008,ID_RECORD=1009,ID_RESAMPLE=1010;
HWND win,cin,cout,info,statusText,recordText,bufferBox,resampleCheck,startButton,stopButton,recordButton;
std::vector<AudioDevice> inputs,outputs;
std::wstring activeStatus;
void SetStatus(const std::wstring& s){SetWindowTextW(statusText,s.c_str());}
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
  label(L"Audioeingang (Aufnahmegerät / Line-In)",18,16,430);cin=CreateWindowW(L"COMBOBOX",L"",WS_CHILD|WS_VISIBLE|CBS_DROPDOWNLIST|WS_VSCROLL,18,40,520,260,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_IN)),nullptr,nullptr);
  label(L"Audioausgang (Wiedergabegerät)",18,82,430);cout=CreateWindowW(L"COMBOBOX",L"",WS_CHILD|WS_VISIBLE|CBS_DROPDOWNLIST|WS_VSCROLL,18,106,520,260,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_OUT)),nullptr,nullptr);
  CreateWindowW(L"BUTTON",L"Aktualisieren",WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON,18,150,120,30,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_REFRESH)),nullptr,nullptr);
  label(L"Puffer-Anforderung",160,154,150);bufferBox=CreateWindowW(L"COMBOBOX",L"",WS_CHILD|WS_VISIBLE|CBS_DROPDOWNLIST,300,150,100,140,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BUFFER)),nullptr,nullptr);
  for(auto t:{L"5 ms",L"10 ms",L"20 ms"})SendMessageW(bufferBox,CB_ADDSTRING,0,(LPARAM)t);SendMessageW(bufferBox,CB_SETCURSEL,1,0);
  resampleCheck=CreateWindowW(L"BUTTON",L"Samplerraten wandeln",WS_CHILD|WS_VISIBLE|BS_AUTOCHECKBOX,405,152,155,28,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_RESAMPLE)),nullptr,nullptr);SendMessageW(resampleCheck,BM_SETCHECK,BST_CHECKED,0);
  startButton=CreateWindowW(L"BUTTON",L"Start",WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON,18,196,100,34,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_START)),nullptr,nullptr);stopButton=CreateWindowW(L"BUTTON",L"Stopp",WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON,130,196,100,34,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_STOP)),nullptr,nullptr);recordButton=CreateWindowW(L"BUTTON",L"Aufnahme …",WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON,244,196,170,34,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_RECORD)),nullptr,nullptr);
  label(L"Formatinformation",18,246,250);info=CreateWindowW(L"EDIT",L"",WS_CHILD|WS_VISIBLE|ES_MULTILINE|ES_READONLY|WS_VSCROLL,18,270,520,116,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_INFO)),nullptr,nullptr);
  statusText=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_LEFT,18,395,520,32,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_STATUS)),nullptr,nullptr);recordText=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_LEFT,18,430,520,26,h,nullptr,nullptr,nullptr);Refresh();return 0;}
 case WM_COMMAND: switch(LOWORD(w)){case ID_REFRESH:Refresh();return 0;case ID_START:Start();return 0;case ID_STOP:StopRoute();activeStatus.clear();SetStatus(L"Inaktiv · gestoppt");UpdateRecordingUi();return 0;case ID_RECORD:ToggleRecording();return 0;case ID_IN:case ID_OUT:if(HIWORD(w)==CBN_SELCHANGE)UpdateInfo();return 0;}break;
 case WM_DEVICECHANGE:if(w==DBT_DEVNODES_CHANGED){SetStatus(L"Geräteänderung erkannt · Aktualisieren drücken");}return 0;
 case WM_TIMER:if(w==1){if(!activeStatus.empty()&&!RouteRunning()){StopRoute();activeStatus.clear();SetStatus(L"Stream abgebrochen · Gerät getrennt oder WASAPI-Fehler; Aktualisieren und erneut auswählen.");}UpdateRecordingUi();}return 0;
 case WM_DESTROY:StopRoute();PostQuitMessage(0);return 0;}return DefWindowProcW(h,m,w,l);}
}
int WINAPI wWinMain(HINSTANCE inst,HINSTANCE, PWSTR,int show){
 CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);INITCOMMONCONTROLSEX c{sizeof(c),ICC_STANDARD_CLASSES};InitCommonControlsEx(&c);
 WNDCLASSW wc{};wc.lpfnWndProc=Proc;wc.hInstance=inst;wc.lpszClassName=L"LineMonitorWindow";wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.hbrBackground=(HBRUSH)(COLOR_WINDOW+1);RegisterClassW(&wc);
  win=CreateWindowW(wc.lpszClassName,L"Line Monitor · WASAPI",WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX, CW_USEDEFAULT,CW_USEDEFAULT,580,500,nullptr,nullptr,inst,nullptr);SetTimer(win,1,500,nullptr);ShowWindow(win,show);
 MSG msg;while(GetMessageW(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}CoUninitialize();return (int)msg.wParam;
}
