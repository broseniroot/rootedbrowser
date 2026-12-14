#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>
#include "shell.h"
#include "browser_labels.h"
#include "storage.h"
#include "include/cef_parser.h"
namespace {
enum {
 AskAI=MENU_ID_USER_FIRST+40, AddAIContext, DesignAIContext,
 SavePage, SavePageAs, CopyPageAddress,
 OpenLink, OpenLinkBg, OpenLinkWindow, CopyLink, SaveLinkAs,
 OpenImage, SaveImage, SaveImageAs, CopyPicture, CopyImageAddress,
 OpenMedia, SaveMedia, CopyMediaAddress, MediaPlayPause, MediaMute, MediaLoop,
 MediaControls, MediaPip,
 SearchSelection, PasteAsPlainText, OpenFrame, ReloadFrame,
 InspectElement, HideElement, OpenSelectionUrl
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
// BUGS-r8955 §9: selected text that is a complete http(s) address opens
// directly. The TARGET must be web; the page it was selected on may be rooted://.
std::string SelectedWebUrl(const std::string& raw){
 size_t a=raw.find_first_not_of(" \t\r\n"),b=raw.find_last_not_of(" \t\r\n");
 if(a==std::string::npos||b-a+1>2048)return "";
 std::string text=raw.substr(a,b-a+1);
 if(text.find_first_of(" \t\r\n")!=std::string::npos)return "";
 CefURLParts parts;if(!CefParseURL(text,parts))return "";
 const std::string scheme=CefString(&parts.scheme);
 if((scheme!="http"&&scheme!="https")||CefString(&parts.host).empty()||!CefString(&parts.username).empty()||!CefString(&parts.password).empty())return "";
 return text;
}
}  // namespace
void ContentClient::OnBeforeContextMenu(CefRefPtr<CefBrowser> b,CefRefPtr<CefFrame> f,CefRefPtr<CefContextMenuParams> p,CefRefPtr<CefMenuModel> m){
 m->Clear();
 const auto labels = BrowserLabels();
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
    m->AddItem(MENU_ID_NO_SPELLING_SUGGESTIONS,labels(L"No spelling suggestions",L"Нет вариантов исправления"));
    m->SetEnabled(MENU_ID_NO_SPELLING_SUGGESTIONS,false);
   }
   m->AddItem(MENU_ID_ADD_TO_DICTIONARY,labels(L"Add to dictionary",L"Добавить в словарь"));
   m->AddSeparator();
  }
  const int flags=p->GetEditStateFlags();
  for(auto item:{std::make_pair(MENU_ID_UNDO,labels(L"Undo",L"Отменить")),{MENU_ID_REDO,labels(L"Redo",L"Повторить")},{MENU_ID_CUT,labels(L"Cut",L"Вырезать")},{MENU_ID_COPY,labels(L"Copy",L"Копировать")},{MENU_ID_PASTE,labels(L"Paste",L"Вставить")}})m->AddItem(item.first,item.second);
  m->AddItem(PasteAsPlainText,labels(L"Paste as plain text",L"Вставить как обычный текст"));
  m->AddItem(MENU_ID_DELETE,labels(L"Delete",L"Удалить"));
  m->AddItem(MENU_ID_SELECT_ALL,labels(L"Select all",L"Выделить всё"));
  m->SetEnabled(MENU_ID_UNDO,flags&CM_EDITFLAG_CAN_UNDO);m->SetEnabled(MENU_ID_REDO,flags&CM_EDITFLAG_CAN_REDO);m->SetEnabled(MENU_ID_CUT,flags&CM_EDITFLAG_CAN_CUT);m->SetEnabled(MENU_ID_COPY,flags&CM_EDITFLAG_CAN_COPY);m->SetEnabled(MENU_ID_PASTE,flags&CM_EDITFLAG_CAN_PASTE);m->SetEnabled(PasteAsPlainText,flags&CM_EDITFLAG_CAN_PASTE);m->SetEnabled(MENU_ID_DELETE,flags&CM_EDITFLAG_CAN_DELETE);m->SetEnabled(MENU_ID_SELECT_ALL,flags&CM_EDITFLAG_CAN_SELECT_ALL);
  m->AddSeparator();
 }else if(!selection.empty()){
  m->AddItem(MENU_ID_COPY,labels(L"Copy",L"Копировать"));m->AddSeparator();
 }
 if(!selection.empty()){
  const std::wstring label=Ellipsize(selection,32);
  if(!label.empty()){
   if(!SelectedWebUrl(selection).empty())m->AddItem(OpenSelectionUrl,labels(L"Open link in new tab",L"Открыть ссылку в новой вкладке"));
   m->AddItem(SearchSelection,labels.Search(label,SearchEngineName()).c_str());
   m->AddSeparator();
  }
 }
 if(!link.empty()){
  if(Web(link)){
   m->AddItem(OpenLink,labels(L"Open link in new tab",L"Открыть ссылку в новой вкладке"));
   m->AddItem(OpenLinkBg,labels(L"Open link in background tab",L"Открыть ссылку в фоновой вкладке"));
   m->AddItem(OpenLinkWindow,labels(L"Open link in new window",L"Открыть ссылку в новом окне"));
  }
  m->AddItem(CopyLink,labels(L"Copy link address",L"Копировать адрес ссылки"));
  if(Savable(link))m->AddItem(SaveLinkAs,labels(L"Save link as…",L"Сохранить ссылку как…"));
  m->AddSeparator();
 }
 if(media==CM_MEDIATYPE_IMAGE&&!source.empty()){
  if(Web(source))m->AddItem(OpenImage,labels(L"Open image in new tab",L"Открыть изображение в новой вкладке"));
  m->AddItem(CopyPicture,labels(L"Copy image",L"Копировать изображение"));
  m->AddItem(CopyImageAddress,labels(L"Copy image address",L"Копировать адрес изображения"));
  if(Savable(source)){
   m->AddItem(SaveImage,labels(L"Download image",L"Скачать изображение"));
   m->AddItem(SaveImageAs,labels(L"Save image as…",L"Сохранить изображение как…"));
  }
  m->AddSeparator();
 }
 if(media==CM_MEDIATYPE_VIDEO||media==CM_MEDIATYPE_AUDIO){
  const bool video=media==CM_MEDIATYPE_VIDEO;
  m->AddItem(MediaPlayPause,(media_flags&CM_MEDIAFLAG_PAUSED)?labels(L"Play",L"Воспроизвести"):labels(L"Pause",L"Пауза"));
  if(!video||media_flags&CM_MEDIAFLAG_HAS_AUDIO){
   m->AddCheckItem(MediaMute,labels(L"Mute",L"Выключить звук"));
   m->SetChecked(MediaMute,(media_flags&CM_MEDIAFLAG_MUTED)!=0);
  }
  m->AddCheckItem(MediaLoop,labels(L"Loop",L"Повторять"));
  m->SetChecked(MediaLoop,(media_flags&CM_MEDIAFLAG_LOOP)!=0);
  m->AddCheckItem(MediaControls,labels(L"Show controls",L"Показывать элементы управления"));
  m->SetChecked(MediaControls,(media_flags&CM_MEDIAFLAG_CONTROLS)!=0);
  if(video)m->AddItem(MediaPip,labels(L"Picture in picture",L"Картинка в картинке"));
  if(!source.empty()){
   if(Web(source))m->AddItem(OpenMedia,video?labels(L"Open video in new tab",L"Открыть видео в новой вкладке"):labels(L"Open audio in new tab",L"Открыть аудио в новой вкладке"));
   m->AddItem(CopyMediaAddress,video?labels(L"Copy video address",L"Копировать адрес видео"):labels(L"Copy audio address",L"Копировать адрес аудио"));
   if(Savable(source))m->AddItem(SaveMedia,video?labels(L"Save video as…",L"Сохранить видео как…"):labels(L"Save audio as…",L"Сохранить аудио как…"));
  }
  m->AddSeparator();
 }
 if(Web(frame)&&frame!=main_frame){
  m->AddItem(OpenFrame,labels(L"Open frame in new tab",L"Открыть этот кадр в новой вкладке"));
  m->AddItem(ReloadFrame,labels(L"Reload frame",L"Перезагрузить кадр"));
  m->AddSeparator();
 }
 m->AddItem(MENU_ID_BACK,labels(L"Back",L"Назад"));m->SetEnabled(MENU_ID_BACK,b->CanGoBack());m->AddItem(MENU_ID_FORWARD,labels(L"Forward",L"Вперёд"));m->SetEnabled(MENU_ID_FORWARD,b->CanGoForward());m->AddItem(MENU_ID_RELOAD,labels(L"Reload",L"Перезагрузить"));m->AddSeparator();
 m->AddItem(SavePage,labels(L"Download page HTML",L"Скачать HTML страницы"));m->SetEnabled(SavePage,Web(page));
 m->AddItem(SavePageAs,labels(L"Save page as…",L"Сохранить страницу как…"));m->SetEnabled(SavePageAs,Web(page));
 m->AddItem(CopyPageAddress,labels(L"Copy page address",L"Копировать адрес страницы"));
 m->AddItem(MENU_ID_PRINT,labels(L"Print…",L"Печать…"));m->AddSeparator();
 if(!selection.empty())m->AddItem(AskAI,labels(L"Explain selection in AI chat…",L"Объяснить выделение в чате ИИ…"));else m->AddItem(AskAI,labels(L"Discuss page in AI chat…",L"Обсудить страницу в чате ИИ…"));
 m->AddItem(AddAIContext,selection.empty()?labels(L"Add page to AI context",L"Добавить страницу в контекст ИИ"):labels(L"Add selection to AI context",L"Добавить выделение в контекст ИИ"));m->AddItem(DesignAIContext,labels(L"Send element to AI for the Design API",L"Отправить элемент в ИИ для Design API"));m->SetEnabled(AskAI,Web(page));m->SetEnabled(AddAIContext,Web(page));m->SetEnabled(DesignAIContext,Web(page)&&!p->IsEditable());m->AddSeparator();
 m->AddItem(MENU_ID_VIEW_SOURCE,labels(L"View page source",L"Просмотр кода страницы"));m->AddItem(HideElement,labels(L"Hide this element",L"Скрыть этот элемент"));m->SetEnabled(HideElement,Web(page)&&!p->IsEditable());m->AddItem(InspectElement,labels(L"Inspect element",L"Исследовать элемент"));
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
 if(id==CopyPicture){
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
 if(id==OpenSelectionUrl){
  const std::string target=SelectedWebUrl(p->GetSelectionText());
  if(!target.empty())shell_->NewTab(target);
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
void RootedShell::ContextToAI(int64_t tab,const std::string& text,const std::string& url,bool send,const std::string& context_kind,int x,int y){
 if(closing_||!Web(url))return;
 auto d=CefDictionaryValue::Create();d->SetString("type","aiContext");d->SetInt("tabId",static_cast<int>(tab));d->SetString("url",url);d->SetString("text",text.substr(0,24000));d->SetBool("send",send);if(!context_kind.empty()){d->SetString("contextKind",context_kind);d->SetInt("x",x);d->SetInt("y",y);}auto value=CefValue::Create();value->SetDictionary(d);std::string event=CefWriteJSON(value,JSON_WRITER_DEFAULT);
 if(!ai_visible_)ToggleAI();
 if(ai_ready_&&ai_browser_)AiEvent(event);else{if(pending_ai_events_.size()>=8)pending_ai_events_.erase(pending_ai_events_.begin());pending_ai_events_.push_back(event);}
}

// ---------------------------------------------------------------------------
// Chrome layer (tab strip / toolbar): a Brave-like tab menu on a tab, the
// standard edit menu in text fields, and no page menu (Back/Print/View source)
// anywhere else.
namespace {
enum TabMenuId {
  TabMenuNewRight = MENU_ID_USER_FIRST + 400,
  TabMenuNewWindow,
  TabMenuReload,
  TabMenuDuplicate,
  TabMenuMute,
  TabMenuClose,
  TabMenuCloseOthers,
  TabMenuCloseRight,
  TabMenuReopen,
};
}  // namespace

void UIClient::OnBeforeContextMenu(CefRefPtr<CefBrowser> b,CefRefPtr<CefFrame>,CefRefPtr<CefContextMenuParams> p,CefRefPtr<CefMenuModel> m){
 CEF_REQUIRE_UI_THREAD();
 menu_tab_=0;
 const int64_t tab=shell_->TakeTabContextTarget();
 if(p->IsEditable()&&!tab)return;  // omnibox: Cut / Copy / Paste
 m->Clear();
 if(tab&&shell_->IsChrome(b)&&shell_->BuildTabContextMenu(tab,m))menu_tab_=tab;
}

bool UIClient::OnContextMenuCommand(CefRefPtr<CefBrowser>,CefRefPtr<CefFrame>,CefRefPtr<CefContextMenuParams>,int command_id,CefContextMenuHandler::EventFlags){
 CEF_REQUIRE_UI_THREAD();
 if(!menu_tab_||command_id<TabMenuNewRight||command_id>TabMenuReopen)return false;
 const int64_t tab=menu_tab_;menu_tab_=0;
 shell_->RunTabContextCommand(tab,command_id);
 return true;
}

int64_t RootedShell::TakeTabContextTarget(){
 const int64_t id=tab_context_target_;const bool fresh=id&&::GetTickCount64()-tab_context_time_<5000;
 tab_context_target_=0;
 return fresh&&Find(id)!=tabs_.end()?id:0;
}

bool RootedShell::BuildTabContextMenu(int64_t id,CefRefPtr<CefMenuModel> m){
 TabIt it=Find(id);if(it==tabs_.end())return false;
 size_t index=0;for(TabIt i=tabs_.begin();i!=it;++i)++index;
 const size_t count=tabs_.size();
 const auto labels = BrowserLabels();
 const bool muted=it->browser?it->browser->GetHost()->IsAudioMuted():it->muted;
 m->AddItem(TabMenuNewRight,labels(L"New tab to the right",L"Новая вкладка справа"));
 m->AddItem(TabMenuNewWindow,labels(L"Open tab in new window",L"Открыть вкладку в новом окне"));
 m->SetEnabled(TabMenuNewWindow,count>1&&!incognito_);
 m->AddSeparator();
 m->AddItem(TabMenuReload,labels(L"Reload",L"Перезагрузить"));m->SetAccelerator(TabMenuReload,'R',false,true,false);
 m->AddItem(TabMenuDuplicate,labels(L"Duplicate tab",L"Дублировать"));
 m->AddItem(TabMenuMute,muted?labels(L"Unmute tab",L"Включить звук на вкладке"):labels(L"Mute tab",L"Отключить звук на вкладке"));
 m->AddSeparator();
 m->AddItem(TabMenuClose,labels(L"Close",L"Закрыть"));m->SetAccelerator(TabMenuClose,'W',false,true,false);
 m->AddItem(TabMenuCloseOthers,labels(L"Close other tabs",L"Закрыть другие вкладки"));m->SetEnabled(TabMenuCloseOthers,count>1);
 m->AddItem(TabMenuCloseRight,labels(L"Close tabs to the right",L"Закрыть вкладки справа"));m->SetEnabled(TabMenuCloseRight,index+1<count);
 m->AddSeparator();
 m->AddItem(TabMenuReopen,labels(L"Reopen closed tab",L"Открыть закрытую вкладку"));m->SetAccelerator(TabMenuReopen,'T',true,true,false);
 m->SetEnabled(TabMenuReopen,!closed_tabs_.empty());
 return true;
}

void RootedShell::RunTabContextCommand(int64_t id,int command){
 TabIt it=Find(id);if(it==tabs_.end())return;
 // A new tab lands right after |id| instead of the end of the strip.
 auto place_after=[this](int64_t anchor,int64_t created){
  if(!created)return;std::vector<int64_t> order;
  for(const auto& t:tabs_){if(t.id==created)continue;order.push_back(t.id);if(t.id==anchor)order.push_back(created);}
  ReorderTabs(order);
 };
 switch(command){
  case TabMenuNewRight:place_after(id,NewTab(""));break;
  case TabMenuDuplicate:{const std::string url=it->url;place_after(id,NewTab(url));break;}
  case TabMenuNewWindow:{if(tabs_.size()<2||incognito_)break;const std::string url=it->url;NewWindowWithUrl(url);CloseTab(id);break;}
  case TabMenuReload:if(it->browser)it->browser->Reload();break;
  case TabMenuMute:ToggleTabAudio(id);break;
  case TabMenuClose:CloseTab(id,true);break;
  case TabMenuCloseOthers:{std::vector<int64_t> ids;for(const auto& t:tabs_)if(t.id!=id)ids.push_back(t.id);ActivateTab(id);for(const int64_t x:ids)CloseTab(x);break;}
  case TabMenuCloseRight:{std::vector<int64_t> ids;bool after=false;for(const auto& t:tabs_){if(after)ids.push_back(t.id);if(t.id==id)after=true;}for(const int64_t x:ids)CloseTab(x);break;}
  case TabMenuReopen:ReopenClosedTab();break;
  default:break;
 }
}
