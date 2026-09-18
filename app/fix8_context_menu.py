#!/usr/bin/env python3
# r8945 patch 8: полноценное контекстное меню по правому клику.
#  - ссылки: новая вкладка / фоновая вкладка / новое окно / копировать адрес /
#    сохранить как…
#  - изображения: открыть, сохранить как…, копировать картинку, копировать адрес
#  - видео и аудио: play/pause, звук, повтор, элементы управления, картинка в
#    картинке, открыть, сохранить как…, копировать адрес
#  - выделение: поиск в выбранной поисковой системе
#  - поля ввода: вставить как обычный текст, удалить, выделить всё,
#    предложения проверки орфографии и «добавить в словарь»
#  - кадры (iframe): открыть кадр в новой вкладке, перезагрузить кадр
#  - страница: сохранить как…, копировать адрес страницы
#  «Сохранить как…» просит системный диалог ровно для одной загрузки.

HEADER = r'''#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>
#include "shell.h"
#include "storage.h"
#include "include/cef_parser.h"
namespace {
enum {
 AskAI=MENU_ID_USER_FIRST+40, AddAIContext, DesignAIContext,
 SavePage, SavePageAs, CopyPageAddress,
 OpenLink, OpenLinkBg, OpenLinkWindow, CopyLink, SaveLinkAs,
 OpenImage, SaveImage, SaveImageAs, CopyImage, CopyImageAddress,
 OpenMedia, SaveMedia, CopyMediaAddress, MediaPlayPause, MediaMute, MediaLoop,
 MediaControls, MediaPip,
 SearchSelection, PasteAsPlainText, OpenFrame, ReloadFrame,
 InspectElement, HideElement
};
bool Web(const std::string& s){return s.rfind("https://",0)==0||s.rfind("http://",0)==0;}
// blob:/data: источники грузятся самим движком, поэтому их тоже можно сохранять.
bool Savable(const std::string& s){return Web(s)||s.rfind("blob:",0)==0||s.rfind("data:",0)==0;}
void CopyText(HWND owner,const CefString& text){auto s=text.ToWString();if(!OpenClipboard(owner))return;HGLOBAL h=GlobalAlloc(GMEM_MOVEABLE,(s.size()+1)*sizeof(wchar_t));if(h){auto p=GlobalLock(h);if(p){memcpy(p,s.c_str(),(s.size()+1)*sizeof(wchar_t));GlobalUnlock(h);EmptyClipboard();if(!SetClipboardData(CF_UNICODETEXT,h))GlobalFree(h);}else GlobalFree(h);}CloseClipboard();}
std::string ClipboardText(HWND owner){
 if(!OpenClipboard(owner))return std::string();
 std::string out;
 if(HANDLE h=GetClipboardData(CF_UNICODETEXT)){
  if(auto p=static_cast<const wchar_t*>(GlobalLock(h))){out=CefString(std::wstring(p)).ToString();GlobalUnlock(h);}
 }
 CloseClipboard();
 return out;
}
// Ни один пользовательский текст не попадает в JS без экранирования.
std::string JsLiteral(const std::string& s){
 std::string out="\"";
 for(unsigned char c:s){
  switch(c){
   case '\\':out+="\\\\";break;
   case '"':out+="\\\"";break;
   case '\n':out+="\\n";break;
   case '\r':out+="\\r";break;
   case '\t':out+="\\t";break;
   case '<':out+="\\u003c";break;
   case '>':out+="\\u003e";break;
   case '&':out+="\\u0026";break;
   default:
    if(c<0x20){char buf[8];sprintf_s(buf,"\\u%04x",c);out+=buf;}
    else out+=static_cast<char>(c);
  }
 }
 out+="\"";
 return out;
}
std::string UrlEncodeUtf8(const std::string& s){
 static const char* kHex="0123456789ABCDEF";
 std::string out;
 for(unsigned char c:s){
  if(std::isalnum(c)||c=='-'||c=='_'||c=='.'||c=='~')out+=static_cast<char>(c);
  else if(c==' ')out+='+';
  else{out+='%';out+=kHex[c>>4];out+=kHex[c&0xF];}
 }
 return out;
}
// Поиск по выделению уважает выбор в rooted://settings (как и омнибокс).
std::string SearchTemplate(){
 const std::string engine=RootedStorage::Setting("search");
 if(engine=="google")return "https://www.google.com/search?q=";
 if(engine=="bing")return "https://www.bing.com/search?q=";
 if(engine=="brave")return "https://search.brave.com/search?q=";
 return "https://duckduckgo.com/?q=";
}
std::wstring SearchEngineName(){
 const std::string engine=RootedStorage::Setting("search");
 if(engine=="google")return L"Google";
 if(engine=="bing")return L"Bing";
 if(engine=="brave")return L"Brave Search";
 return L"DuckDuckGo";
}
std::wstring Ellipsize(const CefString& text,size_t limit){
 std::wstring w=text.ToWString();
 for(auto& ch:w)if(ch==L'\n'||ch==L'\r'||ch==L'\t')ch=L' ';
 size_t begin=w.find_first_not_of(L' ');
 if(begin==std::wstring::npos)return std::wstring();
 size_t end=w.find_last_not_of(L' ');
 w=w.substr(begin,end-begin+1);
 if(w.size()>limit)w=w.substr(0,limit)+L"…";
 return w;
}
void RunMediaJs(CefRefPtr<CefFrame> f,int x,int y,const std::string& action){
 const std::string js=
     "(()=>{const p=document.elementFromPoint("+std::to_string(x)+","+std::to_string(y)+");"
     "let m=p&&p.closest?p.closest('video,audio'):null;"
     "if(!m&&p&&p.querySelector)m=p.querySelector('video,audio');"
     "if(!m)return;try{"+action+"}catch(e){}})()";
 f->ExecuteJavaScript(js,f->GetURL(),0);
}
}  // namespace
void ContentClient::OnBeforeContextMenu(CefRefPtr<CefBrowser> b,CefRefPtr<CefFrame> f,CefRefPtr<CefContextMenuParams> p,CefRefPtr<CefMenuModel> m){
 m->Clear();
 const std::string page=f->GetURL();
 const std::string selection=p->GetSelectionText();
 std::string link=p->GetLinkUrl();
 if(link.empty())link=p->GetUnfilteredLinkUrl();
 const std::string source=p->GetSourceUrl();
 const auto media=p->GetMediaType();
 const int media_flags=p->GetMediaStateFlags();
 const std::string frame=p->GetFrameUrl();
 const std::string main_frame=b->GetMainFrame()?b->GetMainFrame()->GetURL().ToString():page;
 if(p->IsEditable()){
  const std::string misspelled=p->GetMisspelledWord();
  if(!misspelled.empty()){
   std::vector<CefString> suggestions;
   if(p->GetDictionarySuggestions(suggestions)&&!suggestions.empty()){
    const size_t count=suggestions.size()<5?suggestions.size():5;
    for(size_t i=0;i<count;++i)
     m->AddItem(MENU_ID_SPELLCHECK_SUGGESTION_0+static_cast<int>(i),suggestions[i]);
   }else{
    m->AddItem(MENU_ID_NO_SPELLING_SUGGESTIONS,L"Нет вариантов исправления");
    m->SetEnabled(MENU_ID_NO_SPELLING_SUGGESTIONS,false);
   }
   m->AddItem(MENU_ID_ADD_TO_DICTIONARY,L"Добавить в словарь");
   m->AddSeparator();
  }
  const int flags=p->GetEditStateFlags();
  for(auto item:{std::make_pair(MENU_ID_UNDO,L"Отменить"),{MENU_ID_REDO,L"Повторить"},{MENU_ID_CUT,L"Вырезать"},{MENU_ID_COPY,L"Копировать"},{MENU_ID_PASTE,L"Вставить"}})m->AddItem(item.first,item.second);
  m->AddItem(PasteAsPlainText,L"Вставить как обычный текст");
  m->AddItem(MENU_ID_DELETE,L"Удалить");
  m->AddItem(MENU_ID_SELECT_ALL,L"Выделить всё");
  m->SetEnabled(MENU_ID_UNDO,flags&CM_EDITFLAG_CAN_UNDO);m->SetEnabled(MENU_ID_REDO,flags&CM_EDITFLAG_CAN_REDO);m->SetEnabled(MENU_ID_CUT,flags&CM_EDITFLAG_CAN_CUT);m->SetEnabled(MENU_ID_COPY,flags&CM_EDITFLAG_CAN_COPY);m->SetEnabled(MENU_ID_PASTE,flags&CM_EDITFLAG_CAN_PASTE);m->SetEnabled(PasteAsPlainText,flags&CM_EDITFLAG_CAN_PASTE);m->SetEnabled(MENU_ID_DELETE,flags&CM_EDITFLAG_CAN_DELETE);m->SetEnabled(MENU_ID_SELECT_ALL,flags&CM_EDITFLAG_CAN_SELECT_ALL);
  m->AddSeparator();
 }else if(!selection.empty()){
  m->AddItem(MENU_ID_COPY,L"Копировать");m->AddSeparator();
 }
 if(!selection.empty()){
  const std::wstring label=Ellipsize(selection,32);
  if(!label.empty()){
   m->AddItem(SearchSelection,(L"Искать «"+label+L"» в "+SearchEngineName()).c_str());
   m->AddSeparator();
  }
 }
 if(!link.empty()){
  if(Web(link)){
   m->AddItem(OpenLink,L"Открыть ссылку в новой вкладке");
   m->AddItem(OpenLinkBg,L"Открыть ссылку в фоновой вкладке");
   m->AddItem(OpenLinkWindow,L"Открыть ссылку в новом окне");
  }
  m->AddItem(CopyLink,L"Копировать адрес ссылки");
  if(Savable(link))m->AddItem(SaveLinkAs,L"Сохранить ссылку как…");
  m->AddSeparator();
 }
 if(media==CM_MEDIATYPE_IMAGE&&!source.empty()){
  if(Web(source))m->AddItem(OpenImage,L"Открыть изображение в новой вкладке");
  m->AddItem(CopyImage,L"Копировать изображение");
  m->AddItem(CopyImageAddress,L"Копировать адрес изображения");
  if(Savable(source)){
   m->AddItem(SaveImage,L"Скачать изображение");
   m->AddItem(SaveImageAs,L"Сохранить изображение как…");
  }
  m->AddSeparator();
 }
 if(media==CM_MEDIATYPE_VIDEO||media==CM_MEDIATYPE_AUDIO){
  const bool video=media==CM_MEDIATYPE_VIDEO;
  m->AddItem(MediaPlayPause,(media_flags&CM_MEDIAFLAG_PAUSED)?L"Воспроизвести":L"Пауза");
  if(!video||media_flags&CM_MEDIAFLAG_HAS_AUDIO){
   m->AddCheckItem(MediaMute,L"Выключить звук");
   m->SetChecked(MediaMute,(media_flags&CM_MEDIAFLAG_MUTED)!=0);
  }
  m->AddCheckItem(MediaLoop,L"Повторять");
  m->SetChecked(MediaLoop,(media_flags&CM_MEDIAFLAG_LOOP)!=0);
  m->AddCheckItem(MediaControls,L"Показывать элементы управления");
  m->SetChecked(MediaControls,(media_flags&CM_MEDIAFLAG_CONTROLS)!=0);
  if(video)m->AddItem(MediaPip,L"Картинка в картинке");
  if(!source.empty()){
   if(Web(source))m->AddItem(OpenMedia,video?L"Открыть видео в новой вкладке":L"Открыть аудио в новой вкладке");
   m->AddItem(CopyMediaAddress,video?L"Копировать адрес видео":L"Копировать адрес аудио");
   if(Savable(source))m->AddItem(SaveMedia,video?L"Сохранить видео как…":L"Сохранить аудио как…");
  }
  m->AddSeparator();
 }
 if(Web(frame)&&frame!=main_frame){
  m->AddItem(OpenFrame,L"Открыть этот кадр в новой вкладке");
  m->AddItem(ReloadFrame,L"Перезагрузить кадр");
  m->AddSeparator();
 }
 m->AddItem(MENU_ID_BACK,L"Назад");m->SetEnabled(MENU_ID_BACK,b->CanGoBack());m->AddItem(MENU_ID_FORWARD,L"Вперёд");m->SetEnabled(MENU_ID_FORWARD,b->CanGoForward());m->AddItem(MENU_ID_RELOAD,L"Перезагрузить");m->AddSeparator();
 m->AddItem(SavePage,L"Скачать HTML страницы");m->SetEnabled(SavePage,Web(page));
 m->AddItem(SavePageAs,L"Сохранить страницу как…");m->SetEnabled(SavePageAs,Web(page));
 m->AddItem(CopyPageAddress,L"Копировать адрес страницы");
 m->AddItem(MENU_ID_PRINT,L"Печать…");m->AddSeparator();
 if(!selection.empty())m->AddItem(AskAI,L"Объяснить выделение в чате ИИ…");else m->AddItem(AskAI,L"Обсудить страницу в чате ИИ…");
 m->AddItem(AddAIContext,selection.empty()?L"Добавить страницу в контекст ИИ":L"Добавить выделение в контекст ИИ");m->AddItem(DesignAIContext,L"Отправить элемент в ИИ для Design API");m->SetEnabled(AskAI,Web(page));m->SetEnabled(AddAIContext,Web(page));m->SetEnabled(DesignAIContext,Web(page)&&!p->IsEditable());m->AddSeparator();
 m->AddItem(MENU_ID_VIEW_SOURCE,L"Просмотр кода страницы");m->AddItem(HideElement,L"Скрыть этот элемент");m->SetEnabled(HideElement,Web(page)&&!p->IsEditable());m->AddItem(InspectElement,L"Исследовать элемент");
 m->SetAccelerator(MENU_ID_RELOAD,'R',false,true,false);m->SetAccelerator(MENU_ID_PRINT,'P',false,true,false);m->SetAccelerator(MENU_ID_VIEW_SOURCE,'U',false,true,false);m->SetAccelerator(InspectElement,'I',true,true,false);
}
bool ContentClient::OnContextMenuCommand(CefRefPtr<CefBrowser> b,CefRefPtr<CefFrame> f,CefRefPtr<CefContextMenuParams> p,int id,CefContextMenuHandler::EventFlags){
 const std::string url=f->GetURL();
 const HWND owner=b->GetHost()->GetWindowHandle();
 std::string link=p->GetLinkUrl();
 if(link.empty())link=p->GetUnfilteredLinkUrl();
 const std::string source=p->GetSourceUrl();
 if(id==AskAI||id==AddAIContext){if(Web(url))shell_->ContextToAI(tab_id_,p->GetSelectionText(),url,id==AskAI);return true;}
 if(id==DesignAIContext){if(Web(url))shell_->ContextToAI(tab_id_,"",url,false,"designElement",p->GetXCoord(),p->GetYCoord());return true;}
 if(id==OpenLink){if(Web(link))shell_->NewTab(link);return true;}
 if(id==OpenLinkBg){if(Web(link))shell_->NewTab(link,false);return true;}
 if(id==OpenLinkWindow){if(Web(link))shell_->NewWindowWithUrl(link);return true;}
 if(id==CopyLink){CopyText(owner,link);return true;}
 if(id==CopyImageAddress||id==CopyMediaAddress){CopyText(owner,source);return true;}
 if(id==CopyPageAddress){CopyText(owner,url);return true;}
 if(id==OpenImage||id==OpenMedia){if(Web(source))shell_->NewTab(source);return true;}
 if(id==OpenFrame){const std::string frame=p->GetFrameUrl();if(Web(frame))shell_->NewTab(frame);return true;}
 if(id==ReloadFrame){f->ExecuteJavaScript("location.reload()",url,0);return true;}
 if(id==SaveImage||id==SavePage){std::string target=id==SaveImage?source:url;if(Savable(target))b->GetHost()->StartDownload(target);return true;}
 if(id==SaveLinkAs||id==SaveImageAs||id==SaveMedia||id==SavePageAs){
  std::string target=url;
  if(id==SaveLinkAs)target=link;
  else if(id==SaveImageAs||id==SaveMedia)target=source;
  if(!Savable(target))return true;
  shell_->PromptNextDownload();  // ровно одна загрузка спросит путь
  b->GetHost()->StartDownload(target);
  return true;
 }
 if(id==CopyImage){
  if(source.empty())return true;
  // Пишем PNG в буфер обмена силами страницы; если сайт это запрещает —
  // честно падаем в копирование адреса, а не в тишину.
  const std::string js=
      "(async()=>{try{const r=await fetch("+JsLiteral(source)+",{mode:'cors',credentials:'omit'});"
      "const raw=await r.blob();let blob=raw;"
      "if(raw.type!=='image/png'){const bmp=await createImageBitmap(raw);const c=document.createElement('canvas');"
      "c.width=bmp.width;c.height=bmp.height;c.getContext('2d').drawImage(bmp,0,0);"
      "blob=await new Promise(done=>c.toBlob(done,'image/png'));}"
      "await navigator.clipboard.write([new ClipboardItem({'image/png':blob})]);}"
      "catch(e){try{await navigator.clipboard.writeText("+JsLiteral(source)+");}catch(_){}}})()";
  f->ExecuteJavaScript(js,url,0);
  return true;
 }
 if(id==SearchSelection){
  const std::string query=p->GetSelectionText();
  if(!query.empty())shell_->NewTab(SearchTemplate()+UrlEncodeUtf8(query.substr(0,2048)));
  return true;
 }
 if(id==PasteAsPlainText){
  const std::string text=ClipboardText(owner);
  if(!text.empty())f->ExecuteJavaScript("document.execCommand('insertText',false,"+JsLiteral(text.substr(0,100000))+")",url,0);
  return true;
 }
 if(id==MediaPlayPause){RunMediaJs(f,p->GetXCoord(),p->GetYCoord(),"m.paused?m.play():m.pause();");return true;}
 if(id==MediaMute){RunMediaJs(f,p->GetXCoord(),p->GetYCoord(),"m.muted=!m.muted;");return true;}
 if(id==MediaLoop){RunMediaJs(f,p->GetXCoord(),p->GetYCoord(),"m.loop=!m.loop;");return true;}
 if(id==MediaControls){RunMediaJs(f,p->GetXCoord(),p->GetYCoord(),"m.controls=!m.controls;");return true;}
 if(id==MediaPip){RunMediaJs(f,p->GetXCoord(),p->GetYCoord(),"if(document.pictureInPictureElement===m)document.exitPictureInPicture();else if(m.requestPictureInPicture)m.requestPictureInPicture();");return true;}
 if(id==InspectElement){shell_->ActivateTab(tab_id_);shell_->ShowDevTools(p->GetXCoord(),p->GetYCoord());return true;}
 if(id==HideElement){if(Web(url)){std::string js="(()=>{const e=document.elementFromPoint("+std::to_string(p->GetXCoord())+","+std::to_string(p->GetYCoord())+");if(e&&![document.body,document.documentElement].includes(e)&&!e.closest('input,textarea,[contenteditable]'))e.remove()})()";f->ExecuteJavaScript(js,url,0);}return true;}
 return false;
}
'''

P = 'src/context_menu.cc'
s = open(P, encoding='utf-8').read()
marker = 'void RootedShell::ContextToAI('
assert s.count(marker) == 1, 'anchor: ContextToAI'
assert 'SearchSelection' not in s, 'already patched'
tail = s[s.index(marker):]
open(P, 'w', encoding='utf-8').write(HEADER + tail)
print('rewrote', P)

# --- одноразовый системный диалог для «Сохранить как…» --------------------
P = 'src/shell.h'
s = open(P, encoding='utf-8').read()
old = '  std::map<int,std::wstring> paths;\n private:\n  RootedShell* shell_;\n'
assert s.count(old) == 1, 'anchor: DownloadClient members'
s = s.replace(old, (
'  std::map<int,std::wstring> paths;\n'
'  // «Сохранить как…» просит системный диалог ровно для одной загрузки.\n'
'  void PromptNext(){prompt_next_=true;}\n'
' private:\n'
'  RootedShell* shell_;\n'
'  bool prompt_next_=false;\n'))
old = '  void ShowDevTools(int inspectX=-1,int inspectY=-1);\n'
assert s.count(old) == 1, 'anchor: ShowDevTools decl'
s = s.replace(old, old + '  void PromptNextDownload();  // следующая загрузка спросит путь\n')
open(P, 'w', encoding='utf-8').write(s)
print('patched', P)

P = 'src/panels.cc'
s = open(P, encoding='utf-8').read()
old = '  bool ask=RootedStorage::Setting("downloadAsk")=="1"||collision=="ask";'
assert s.count(old) == 1, 'anchor: download ask'
s = s.replace(old, '  bool ask=prompt_next_||RootedStorage::Setting("downloadAsk")=="1"||collision=="ask";prompt_next_=false;')
assert 'RootedShell::PromptNextDownload' not in s
s = s.rstrip('\n') + '\nvoid RootedShell::PromptNextDownload(){if(download_client_)download_client_->PromptNext();}\n'
open(P, 'w', encoding='utf-8').write(s)
print('patched', P)
