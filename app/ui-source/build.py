#!/usr/bin/env python3
"""Build the existing ROOTED resources. Python standard library only."""
from pathlib import Path
import sys,json,shutil,base64,re,html,zipfile,io
WORK=Path(__file__).resolve().parent
from api_contract import synchronize, ContractError
try:
 revision, permission_count, method_count, topic_count = synchronize(WORK.parent, 'check' if '--check-api' in sys.argv else 'write' if '--update-api' in sys.argv else 'auto')
 print('API contract:', revision, permission_count, 'permissions,', method_count, 'methods,', topic_count, 'help topics checked')
except (ContractError, ValueError, KeyError, OSError) as error:
 raise SystemExit('API contract check failed: ' + str(error))
if '--check-api' in sys.argv: raise SystemExit(0)
arguments=[arg for arg in sys.argv[1:] if arg != '--update-api']
# r8955: without an argument the build updates the shipped tree (app/ui, app/src, app/preview.html),
# exactly like the CMake step; a separate app/generated copy used to drift silently.
OUT=Path(arguments[0]).resolve() if arguments else WORK.parent
UI=OUT/'ui';UI.mkdir(parents=True,exist_ok=True)
css=(WORK/'common.css').read_text(encoding='utf-8')+'\n'+(WORK/'notifications.css').read_text(encoding='utf-8')+'\n'+(WORK/'design.css').read_text(encoding='utf-8')+'\n'+(WORK/'phase6.css').read_text(encoding='utf-8')+'\n'+(WORK/'workspace.css').read_text(encoding='utf-8')+'\n'+(WORK/'ui-v2.css').read_text(encoding='utf-8');common=(WORK/'common.js').read_text(encoding='utf-8')+'\n'+(WORK/'module-design.js').read_text(encoding='utf-8')+'\n'+(WORK/'design-api.js').read_text(encoding='utf-8');pages=(WORK/'pages.js').read_text(encoding='utf-8')
def script(s):return '<script>'+s.replace('</script','<\\/script')+'</script>'
def ic(name):return '<span data-icon="'+name+'" aria-hidden="true"></span>'
def button(id,icon,label,hidden=False):return '<button type="button" id="'+id+'" title="'+html.escape(label,quote=True)+'" aria-label="'+html.escape(label,quote=True)+'"'+(' hidden' if hidden else '')+'>'+ic(icon)+'</button>'
def brand():return '<div class="brand"><span class="brand-word">Rooted</span></div>'
from i18n_build import catalogs, compile_page
# UI v2: version badge next to the wordmark, read from the single version source.
VERSION=re.search(r'#define ROOTED_VERSION_STRING "([^"]+)"',(WORK.parent/'src'/'version.h').read_text(encoding='utf-8')).group(1)
def sidebar_brand():return '<div class="brand"><span class="brand-text"><span class="brand-word">Rooted</span><span class="brand-version" title="Версия ROOTED">'+VERSION+'</span></span></div>'
# Settings categories live in the one sidebar as sub-items of «Настройки» (plan §11.4).
SETTINGS_CATEGORIES=(('s-main','Основное','search'),('s-appearance','Внешний вид','palette'),('s-ai','ИИ и модули','automation'),('s-mcp','MCP-серверы','modules'),('s-browser','Загрузки и данные','downloads'),('s-danger','Сброс','trash'))
SECTIONS=[('settings','Настройки','settings'),('import','Импорт данных','import'),('passwords','Пароли','key'),('hotkeys','Горячие клавиши','keyboard'),('design','Дизайн','palette'),('automation','Automation API','automation'),('modules','Модули','modules'),('history','История','history'),('bookmarks','Закладки','bookmark'),('downloads','Загрузки','downloads'),('shields','Блокировщик','shield')]
# The one sidebar source (design.html is patched with it too). The active item is
# marked in the markup, so the first frame already shows it; .nav-glow is the
# highlight that glides between sections during the cross-document transition.
# BUGS-r8955 §18: the sidebar scroll used to come back over async IPC
# (sidebarState) AFTER the first frame, so the new document painted the list
# at scrollTop 0 and then snapped back: the whole column jumped up and down,
# most visibly on «История». Restore it synchronously while parsing, before
# the render-blocked first frame and the view-transition snapshot. It must run
# after .sidebar-bottom is parsed: before that the list does not overflow yet
# and scrollTop clamps to 0 (data.html paints that frame before DOMContentLoaded).
SIDEBAR_SCROLL='<script>(()=>{try{const n=document.currentScript.parentNode.querySelector(".nav-list"),v=sessionStorage.getItem("rooted.sidebar.scroll");if(!n||v===null)return;n.scrollTop=Math.max(0,+v||0);const a=n.querySelector(\'[aria-current="page"]\');if(a){const r=a.getBoundingClientRect(),b=n.getBoundingClientRect();if(r.top<b.top)n.scrollTop-=b.top-r.top;else if(r.bottom>b.bottom)n.scrollTop+=r.bottom-b.bottom;}}catch(_){}})()</script>'
NAV_SUB_INIT='<script>(()=>{try{const s=document.currentScript.previousElementSibling,b=s.parentNode.querySelector(".nav-toggle"),p=document.body.dataset.page,auto=p==="settings"||p==="providers";let pref=null,shown=null;try{pref=localStorage.getItem("rooted.nav.settingsOpen")}catch(_){}try{shown=sessionStorage.getItem("rooted.nav.settingsShown")}catch(_){}const want=pref===null?auto:pref==="1",start=shown===null?want:shown==="1";s.dataset.collapsed=String(!start);s.inert=!start;b&&b.setAttribute("aria-expanded",String(start));s.dataset.want=String(want)}catch(_){}})()</script>'
def sidebar(active=''):
 parent='settings' if active=='providers' else active
 def sub():
  # On the settings page the sub-list IS the category switcher (.settings-subnav,
  # pages.js scroll-spy); elsewhere the same items are plain links into settings.
  on=active=='settings'
  items=''.join('<a class="nav-sub-link settings-subnav-link" style="--i:'+str(n)+'" href="'+('#'+i if on else 'rooted://settings#'+i)+'"'+(' data-snav="'+i+'"' if on else '')+(' aria-current="true"' if active=='providers' and i=='s-ai' else '')+'>'+ic(icon)+'<span>'+label+'</span></a>' for n,(i,label,icon) in enumerate(SETTINGS_CATEGORIES))
  # 8.9.9.9 C2: a real accordion. The initial state is fixed by NAV_SUB_INIT
  # before the first frame (previous page's visible state), common.js then
  # animates to the wanted state and owns the toggle.
  return '<div class="nav-sub'+(' settings-subnav' if on else '')+'" id="navSettingsSub" data-collapsed="'+('false' if parent=='settings' else 'true')+'" role="group" aria-label="Категории настроек"><div>'+items+'</div></div>'+NAV_SUB_INIT
 links=''.join(('<div class="nav-group">' if name=='settings' else '')+'<a class="nav-link'+(' has-toggle' if name=='settings' else '')+'" href="rooted://'+name+'" data-go="'+name+'" title="'+label+'"'+(' aria-current="page"' if name==parent else '')+'><span class="nav-glow" aria-hidden="true"></span>'+ic(icon)+'<span class="nav-label">'+label+'</span>'+'</a>'+('<button type="button" class="nav-toggle" aria-controls="navSettingsSub" aria-expanded="'+('true' if parent=='settings' else 'false')+'" title="Свернуть или развернуть подменю «Настройки»" aria-label="Подменю «Настройки»"><span class="nav-chevron" aria-hidden="true">'+ic('chevron')+'</span></button>'+sub()+'</div>' if name=='settings' else '') for name,label,icon in SECTIONS)
 tab='<script>(()=>{const t=new URLSearchParams(location.search).get("tab")||(location.hostname==="bookmarks"?"bookmarks":"history");document.querySelector(\'.nav-list [data-go="\'+(t==="bookmarks"?"bookmarks":"history")+\'"]\')?.setAttribute("aria-current","page")})()</script>' if active=='data' else ''
 return '<aside class="sidebar">'+sidebar_brand()+'<p class="nav-caption">Настройки и разделы</p><nav class="nav-list" aria-label="Разделы браузера">'+links+'</nav>'+tab+'<div class="sidebar-bottom"><div class="sidebar-card"><button type="button" class="sidebar-item" data-palette-open title="Поиск по всем разделам и настройкам">'+ic('search')+'<span class="sidebar-item-label">Поиск</span><kbd>Ctrl K</kbd></button><a class="button" href="rooted://app/newtab.html" data-go="newtab">'+ic('plus')+'Новая вкладка</a></div><p class="sidebar-note">Всё на своём месте.</p></div>'+SIDEBAR_SCROLL+'</aside>'
# UI v2 Ctrl K palette: the index of every service page is filled in after all
# pages are written (see palette_index below), the script itself is shared.
PALETTE='<script>window.ROOTED_PALETTE=/*ROOTED_PALETTE_INDEX*/null</script>'+script((WORK/'palette.js').read_text(encoding='utf-8'))
def document(title,body,page,cls=''):
 return '<!doctype html>\n<html lang="ru" data-ui="v2"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>'+html.escape(title)+' — Rooted</title><link rel="preload" href="rooted://app/inter-rooted.woff2" as="font" type="font/woff2" crossorigin><style>'+css+'</style>'+script(common)+'</head><body class="'+cls+'" data-page="'+page+'">'+body+script(pages)+PALETTE+('<script src="rooted://app/downloads.js"></script>' if page=='downloads' else '')+script((WORK/'notifications.js').read_text(encoding='utf-8'))+'</body></html>'
def crumbs(page,title):
 # UI v2 breadcrumbs: «Настройки › <категория>»; the category part is kept current by pages.js.
 if page=='settings':return '<nav class="page-crumbs" aria-label="Путь"><span>Настройки</span>'+ic('chevron').replace('data-icon','class="crumb-sep" data-icon')+'<span id="settingsCrumb" aria-current="page">Основное</span></nav>'
 return ''
def section(title,subtitle,body,page,actions=''):return document(title,sidebar(page)+'<main class="page-main"><div class="page-inner"><header class="page-header">'+crumbs(page,title)+'<h1 id="pageTitle">'+title+'</h1><p id="pageSubtitle">'+subtitle+'</p>'+('<div class="header-actions">'+actions+'</div>' if actions else '')+'</header>'+body+'</div></main>',page)
def search(label,clear=False,datefilter=False):return '<div class="search-row"><label class="search-field">'+ic('search')+'<span class="sr-only">'+label+'</span><input id="q" type="search" placeholder="'+label+'" autocomplete="off" spellcheck="false"></label>'+('<button type="button" class="icon-button danger" id="clearbtn" title="Очистить историю" aria-label="Очистить историю">'+ic('trash')+'</button>' if clear else '')+'</div>'+('<div class="date-filter-row" id="dateFilterRow" hidden><label class="date-field"><span>День</span><input id="fdate" type="date" title="Показать визиты за этот день"></label><label class="date-field"><span>Час</span><select id="ftime" title="Только этот час (00–23)"><option value="">Любой час</option>'+''.join('<option value="%02d:00">%02d:00–%02d:59</option>'%(h,h,h) for h in range(24))+'</select></label><button type="button" class="quiet-button" id="fdateClear" title="Сбросить дату и время" aria-label="Сбросить дату и время" hidden>×</button></div>' if datefilter else '')+'<div class="list-heading"><h2>Ваши '+('файлы' if 'загруз' in label else 'страницы')+'</h2><span class="list-count" id="listCount" role="status"></span></div><div id="list" aria-live="polite"></div>'
(UI/'data.html').write_text(section('История','Вернуться к тому, что было важным.',search('Поиск по истории',True,True),'data'),encoding='utf-8')
(UI/'downloads.html').write_text(section('Загрузки','Ваши файлы — всегда под рукой.',search('Поиск по загрузкам')+'<p class="downloads-note">Папка сохранения задаётся в настройках загрузок. Сеть — суммарная скорость загрузок ROOTED, не всего устройства.</p>','downloads'),encoding='utf-8')
# Ф4 — rooted://shields. Страница самодостаточная: хост rooted://shields отдаёт
# только /shields.html, поэтому CSS и shields.js вшиваются внутрь.
shields_body='''<div class="status" id="shieldsStatus" role="status" hidden></div>
<section class="panel shields-hero"><div><p class="eyebrow">ТЕКУЩИЙ САЙТ</p><h2 id="siteHost">—</h2><p id="siteNote">Загрузка…</p></div>
<div class="shields-counts"><div><b id="countSite">0</b><span id="countSiteLabel">запросов на этом сайте</span></div><div><b id="countSession">0</b><span>за сессию</span></div><div><b id="countLifetime">0</b><span>за всё время</span></div></div>
<div class="shields-breakdown" id="siteBreakdown"></div></section>
<h2 class="section-title">Этот сайт</h2><section class="panel" id="sitePanel"></section>
<div class="shields-actions"><button type="button" class="quiet-button" id="resetSite" hidden>Сбросить настройки сайта</button><button type="button" class="quiet-button" id="resetCounters">Обнулить счётчики сессии</button></div>
<h2 class="section-title">По умолчанию — для всех сайтов</h2><section class="panel" id="globalPanel"></section>
<h2 class="section-title">Списки фильтров</h2><section class="panel"><div class="setting-row"><div class="setting-label"><strong id="listsSummary">Загрузка…</strong><p id="listsNote">Встроенные списки плюс ваши файлы ads.txt, trackers.txt, telemetry.txt, custom.txt в папке filters профиля.</p></div><button type="button" class="button" id="reloadLists">Перечитать списки</button></div><div id="listFiles"></div></section>
<h2 class="section-title">Сайты с особыми настройками</h2><section class="panel"><div id="siteList"></div></section>
<p class="shields-privacy">Блокировщик работает локально: списки хранятся в профиле, ничего не отправляется наружу. Переходы по адресной строке никогда не блокируются правилами списков — блокируются только вложенные запросы страницы.</p>'''
(UI/'shields.html').write_text(section('Блокировщик','Реклама, трекеры и лишние метки остаются снаружи.',shields_body,'shields').replace('</body>',script((WORK/'shields.js').read_text(encoding='utf-8'))+'</body>'),encoding='utf-8')
# Ф6 — локальный WebSocket/JSON-RPC и opt-in CDP. Токен никогда не попадает
# в исходный HTML: native возвращает его только после явного Reveal.
automation_body='''<div class="status" id="automationStatus" role="status" hidden></div>
<div class="p6-hero"><section class="p6-hero-card"><p class="p6-kicker"><span class="dot" id="automationDot"></span><span id="automationState">Проверка сервера…</span></p><h2>Управляйте ROOTED локально</h2><p>WebSocket + JSON-RPC 2.0 для скриптов, тестов и ваших инструментов. Сервер принимает подключения только на 127.0.0.1 и требует токен.</p></section><div class="p6-stats"><div class="p6-stat"><span>Endpoint</span><strong id="automationEndpoint">—</strong></div><div class="p6-stat"><span>Клиенты</span><strong id="automationClients">0</strong></div><div class="p6-stat"><span>Automation API</span><strong id="automationVersion">v2</strong></div><div class="p6-stat"><span>DevTools Protocol</span><strong id="cdpRuntime">Выключен</strong></div></div></div>
<h2 class="section-title">Automation API</h2><section class="panel"><div class="setting-row switch-row"><div class="setting-label" id="automationEnabledLabel"><strong>WebSocket-сервер</strong><p>Loopback-only, до четырёх внешних клиентов, сообщения до 8 МиБ</p></div><button type="button" class="switch" id="automationEnabled" role="switch" aria-checked="false" aria-labelledby="automationEnabledLabel" disabled><span class="switch-track"></span></button></div><div class="setting-row"><label class="setting-label" for="automationPort"><strong>Предпочитаемый порт</strong><p>Если занят, ROOTED выберет следующий свободный</p></label><input class="select" id="automationPort" type="number" min="1024" max="65535" value="19377"></div><div class="setting-row"><div class="setting-label"><strong>Токен доступа</strong><p>Зашифрован DPAPI. Не вставляется на страницу до нажатия «Показать».</p></div><div class="p6-token"><input id="tokenValue" type="password" readonly value="•••••••••••••••••••••••••••••••••••••••••••" aria-label="Токен Automation API"><button type="button" class="button" id="revealToken">Показать</button><button type="button" class="button" id="hideToken" hidden>Скрыть</button><button type="button" class="quiet-button" id="rotateToken">Сменить</button></div></div></section>
<h2 class="section-title">Расширенные права v2</h2><section class="panel"><div class="setting-row switch-row"><div class="setting-label" id="externalV2Label"><strong>Расширенные права внешних клиентов</strong><p>Только чтение/наблюдение tabs, nav, media, system и design. По умолчанию выключено.</p></div><button type="button" class="switch" id="externalV2" role="switch" aria-checked="false" aria-labelledby="externalV2Label"><span class="switch-track"></span></button></div></section>\n<h2 class="section-title">Chrome DevTools Protocol</h2><section class="panel"><div class="setting-row switch-row"><div class="setting-label" id="cdpEnabledLabel"><strong>Удалённая отладка CDP</strong><p>Полный Chromium DevTools Protocol на 127.0.0.1</p></div><button type="button" class="switch" id="cdpEnabled" role="switch" aria-checked="false" aria-labelledby="cdpEnabledLabel" disabled><span class="switch-track"></span></button></div><div class="setting-row"><label class="setting-label" for="cdpPort"><strong>Предпочитаемый CDP-порт</strong><p>ROOTED начнёт с этого порта и найдёт свободный</p></label><input class="select" id="cdpPort" type="number" min="1024" max="65535" value="9222"></div><p class="p6-note warning" id="cdpWarning" hidden><strong>Без токена.</strong> Любое локальное приложение сможет полностью управлять страницами через CDP. Включайте только для отладки и автоматизации, которой доверяете.</p></section>
<div class="p6-stack" style="margin:16px 0 30px"><p class="p6-note" id="restartNotice" hidden>Изменение порта или CDP применяется после перезапуска ROOTED.</p><div class="p6-actions"><button type="button" class="button primary" id="restartAutomation" hidden>Перезапустить ROOTED</button><button type="button" class="button" id="showAutomationExample">Показать пример</button><a class="button" href="rooted://app/automation-openapi.json" download="rooted-automation-openapi.json">Скачать OpenAPI</a><a class="button" href="rooted://app/rooted-automation-api.md">Полное руководство</a><a class="button" href="rooted://app/phase6-docs.zip" download="rooted-phase6-docs.zip">Docs + примеры ZIP</a></div><pre class="p6-example" id="automationExample" hidden></pre></div>
<div class="p6-grid"><section class="panel p6-console"><div class="p6-console-head"><strong>Живая консоль</strong><button type="button" class="quiet-button" id="clearConsole">Очистить</button><button type="button" class="button" id="consoleConnect">Подключить</button></div><pre class="p6-console-log" id="consoleLog" aria-live="polite">Консоль не подключена.</pre><form class="p6-console-form" id="consoleForm"><input class="p6-console-input" id="consoleMethod" value="ping" aria-label="Метод JSON-RPC"><input class="p6-console-input" id="consoleParams" value="{}" aria-label="Параметры JSON"><button type="submit" class="button primary" id="consoleSend" disabled>Вызвать</button></form></section><section class="panel"><div class="p6-console-head"><strong>Методы</strong><span class="p6-chip" id="catalogCount">Загрузка…</span></div><div class="p6-methods" id="methodList" aria-label="Методы Automation API"></div></section></div>'''
(UI/'automation.html').write_text(section('Automation API','Локальный интерфейс для надёжной автоматизации браузера.',automation_body,'automation').replace('</body>',script((WORK/'phase6.js').read_text(encoding='utf-8'))+'</body>'),encoding='utf-8')

modules_body='''<div class="status" id="modulesStatus" role="status" hidden></div>
<div class="p6-hero"><section class="p6-hero-card"><p class="p6-kicker"><span class="dot" id="hostDot"></span><span id="hostState">Проверка хоста…</span></p><h2>Локальные модули — отдельно от браузера</h2><p>JavaScript выполняется в изолированном rooted_module_host.exe. Каждый доступ разрешается manifest, а новый или созданный ИИ модуль всегда выключен до вашего подтверждения.</p></section><div class="p6-stats"><div class="p6-stat"><span>Найдено</span><strong id="moduleCount">0</strong></div><div class="p6-stat"><span>Module API</span><strong id="moduleApi">v2</strong></div><div class="p6-stat wide"><span>Папка профиля</span><strong>%LOCALAPPDATA%\\Rooted\\modules</strong></div></div></div>
<div class="p6-modules-toolbar" role="toolbar" aria-label="Действия с модулями"><div class="host-state"><span class="status-dot" id="hostDotSmall"></span>Host process + изолированные JScript STA workers</div><div class="p6-toolbar-group"><button type="button" class="button" id="openModulesFolder">Открыть папку</button><button type="button" class="button" id="refreshModules">Обновить</button><button type="button" class="button primary" id="rescanModules">Пересканировать</button></div></div>
<nav class="p6-doc-links" aria-label="Документация модулей"><span class="p6-doc-label">Документация</span><a class="p6-doc-link" href="rooted://app/rooted-module-api.md">Полное руководство</a><a class="p6-doc-link" href="rooted://app/rooted-module-manifest.schema.json" download="rooted-module-manifest.schema.json">Manifest schema</a><a class="p6-doc-link" href="rooted://app/phase6-docs.zip" download="rooted-phase6-docs.zip">Docs + примеры ZIP</a></nav>
<div class="module-grid" id="moduleGrid" aria-live="polite"></div>
<h2 class="section-title">Последние события</h2><section class="panel"><div class="p6-console-head"><strong>modules.log · 200 строк</strong><button type="button" class="quiet-button" id="openModuleLog">Открыть файл</button></div><pre class="p6-log" id="moduleLog">Загрузка…</pre></section>
<p class="p6-note" style="margin-top:16px"><strong>Модель доверия.</strong> Статическая проверка и анализ ИИ помогают найти риск, но не делают код безопасным. Перед включением ROOTED покажет разрешения и потребует отдельную отметку «Я понимаю риск».</p>'''
(UI/'modules.html').write_text(section('Модули','Расширяйте ROOTED без смешивания доверенного и стороннего кода.',modules_body,'modules').replace('</body>',script((WORK/'phase6.js').read_text(encoding='utf-8'))+'</body>'),encoding='utf-8')
# AI-CHAT-STYLES-PLAN §4: «Вид ИИ-чата». Keep in sync with storage.h
# RootedAiChatStyleId and common.js AI_STYLES (tests/ai_styles_offline.py).
AI_STYLES=[('base','Базовый'),('glass','Аврора'),('cosmos','Космос'),('paper','Бумага'),('graphite','Графит'),('studio','Студия'),('neon','Неон'),('editorial','Журнал')]
AI_STYLE_OPTIONS=''.join('<option value="'+k+'">'+v+'</option>' for k,v in AI_STYLES)
accents=''.join('<button type="button" class="accent-option" data-accent-choice="'+key+'" aria-label="'+label+'" title="'+label+'" aria-pressed="false"><span class="accent-dot" style="--swatch:'+color+'">'+ic('check')+'</span></button>' for key,label,color in [('mint','Мята','#b6e9c7'),('ice','Лёд','#b3d3ff'),('sand','Песок','#edc8a0'),('lilac','Сирень','#d2c3f5')])
settings='''<div class="status" id="settingsStatus" role="status" hidden></div>
<h2 class="section-title">Поиск</h2><section class="panel"><div class="setting-row"><label class="setting-label" for="search"><strong>Поисковая система</strong><p>Для адресной строки и новой вкладки</p></label><select class="select" id="search"><option value="ddg">DuckDuckGo</option><option value="google">Google</option><option value="bing">Bing</option><option value="brave">Brave Search</option></select></div><div class="setting-row"><label class="setting-label" for="searchSuggestions"><strong>Поисковые подсказки в адресной строке</strong><p>Локальные — всегда, сетевые — только с вашего согласия.</p><details class="setting-more"><summary>Подробнее о приватности</summary><p>При включении поисковые фразы отправляются выбранному поисковику во время ввода. Адреса и похожие на секреты строки остаются локально. История, закладки и вкладки работают без сети. Подсказки включены по умолчанию и приходят с бесплатных публичных endpoint-ов поисковика (Brave Search использует автодополнение DuckDuckGo). В списке не более трёх сетевых подсказок.</p></details></label><select class="select" id="searchSuggestions"><option value="0">Только локальные</option><option value="1">Добавлять поисковые</option></select></div></section>
<h2 class="section-title">Страницы ошибок</h2><section class="panel"><div class="setting-row"><label class="setting-label" for="errorPages"><strong>Ошибки загрузки сайтов</strong><p>Кастомный экран не меняет адрес и историю; F5 повторяет исходный запрос</p></label><select id="errorPages" class="select"><option value="custom">Экран ROOTED</option><option value="chromium">Стандартная страница Chromium</option></select></div></section>
<h2 class="section-title" id="video">Видео</h2><section class="panel" id="codecPanel"><div class="setting-row switch-row"><div class="setting-label" id="codecCompatLabel"><strong>Совместимость H.264/AAC</strong><p id="codecCompatText">Перекодирует H.264/AAC в VP9/Opus в отдельном процессе, когда сайт не может показать видео иначе</p></div><button type="button" class="switch" id="codecCompat" role="switch" aria-checked="true" aria-labelledby="codecCompatLabel"><span class="switch-track"></span></button></div><div class="setting-row switch-row"><div class="setting-label" id="codecGpuLabel"><strong>Аппаратное декодирование</strong><p id="codecGpuText">Распаковывает H.264 на видеокарте — меньше нагрузка на процессор, картинка та же. При ошибке видеокарты — автоматически на процессоре</p></div><button type="button" class="switch" id="codecGpu" role="switch" aria-checked="true" aria-labelledby="codecGpuLabel"><span class="switch-track"></span></button></div><div class="setting-row switch-row"><div class="setting-label" id="codecAutoLabel"><strong>Автоматически на всех сайтах</strong><p id="codecAutoText">Включается только там, где сайт отдаёт видео в H.264/AAC: YouTube и другие сайты с VP9/AV1 играют как обычно, без перекодирования</p></div><button type="button" class="switch" id="codecAuto" role="switch" aria-checked="true" aria-labelledby="codecAutoLabel"><span class="switch-track"></span></button></div><div class="setting-row" id="codecExcludeRow"><label class="setting-label" for="codecExclude"><strong>Кроме сайтов</strong><p>Домены через запятую, поддомены включаются автоматически. Встроенный плеер следует сайту вкладки</p></label><input class="select" id="codecExclude" type="text" spellcheck="false" autocomplete="off" maxlength="2000" placeholder="например, youtube.com"></div><div class="setting-row" id="codecSitesRow" hidden><label class="setting-label" for="codecSites"><strong>Сайты</strong><p>Домены через запятую, поддомены включаются автоматически. Встроенный плеер следует сайту вкладки</p></label><input class="select" id="codecSites" type="text" spellcheck="false" autocomplete="off" maxlength="2000" placeholder="twitch.tv,vkvideo.ru,vk.com,rutube.ru,ok.ru"></div><p class="p6-note" id="codecNote">Применяется после перезапуска ROOTED. Сжатие в VP9 всегда идёт на процессоре, поэтому нагрузка выше, чем при обычном воспроизведении; живые трансляции идут с задержкой около секунды.</p></section>
<h2 class="section-title">Оформление</h2><section class="panel"><div class="setting-row"><label class="setting-label" for="theme"><strong>Тема интерфейса</strong><p>Спокойный фон для вашего пространства</p></label><div class="appearance-control"><select class="select" id="theme" data-ui-choice="cards"><option value="dark">Тёмная</option><option value="light">Светлая</option><option value="system">Как в системе</option><option value="custom" disabled>Кастомная Design-тема</option></select><small id="customAppearanceNote" hidden>Управляется активным пресетом в разделе «Дизайн».</small></div></div><div class="setting-row"><label class="setting-label" for="uiScale"><strong>Масштаб интерфейса</strong><p>Вкладки, панели, меню, ИИ и служебные страницы. Масштаб сайтов не меняется.</p></label><div class="appearance-control"><select class="select" id="uiScale" data-search="off"><option value="auto">Как в Windows</option><option value="80">80 %</option><option value="90">90 %</option><option value="110">110 %</option><option value="125">125 %</option><option value="150">150 %</option><option value="175">175 %</option><option value="200">200 %</option></select><small id="uiScaleNote">Применяется сразу, без перезапуска.</small></div></div><div class="setting-row ai-style-row"><label class="setting-label" for="aiChatStyle"><strong>Вид ИИ-чата</strong><p>Оформление панели ИИ. Все функции чата есть в каждом виде, переключение не прерывает задачу</p></label><div class="appearance-control"><select class="select" id="aiChatStyle" data-ui-choice="cards" data-art-prefix="ai-">'''+AI_STYLE_OPTIONS+'''</select><small id="aiChatStyleNote">Применяется сразу, без перезапуска.</small></div></div><div class="setting-row"><div class="setting-label"><strong>Цвет акцента</strong><p>Только там, где он нужен</p></div><div class="accent-options" role="group" aria-label="Цвет акцента">'''+accents+'''</div></div><div class="setting-row switch-row"><div class="setting-label" id="barLabel"><strong>Панель закладок</strong><p>Быстрый доступ под адресной строкой</p></div><button type="button" class="switch" id="showBar" role="switch" aria-checked="true" aria-labelledby="barLabel"><span class="switch-track"></span></button></div><div class="setting-row switch-row"><div class="setting-label" id="audioVizLabel"><strong>Визуализация звука</strong><p>Полоски спектра по бокам адресной строки, пока играет музыка</p></div><button type="button" class="switch" id="audioVisualizer" role="switch" aria-checked="true" aria-labelledby="audioVizLabel"><span class="switch-track"></span></button></div><div class="setting-row"><label class="setting-label" for="audioVizStyle"><strong>Вид визуализации</strong><p>Как рисуется спектр. Темы и модули могут добавлять свои стили</p></label><select id="audioVizStyle" class="select"><option value="bars">Полоски</option><option value="columns">Столбики (снизу вверх)</option><option value="wave">Волна</option><option value="dots">Точки</option><option value="line">Линия</option><option value="theme">Из темы или модуля</option></select></div><div class="setting-row" id="audioVizRoundRow"><label class="setting-label" for="audioVizRound"><strong>Скругление</strong><p>Концы полосок и столбиков: прямые, скруглённые сверху или с обеих сторон</p></label><select id="audioVizRound" class="select"><option value="none">Нет</option><option value="top">Сверху</option><option value="both">С обеих сторон</option></select></div><div class="setting-row"><label class="setting-label" for="audioVizScope"><strong>Где показывать</strong><p>«Только на вкладке со звуком» — визуализация открытой вкладки, если звук играет именно в ней</p></label><select id="audioVizScope" class="select"><option value="browser">Во всём браузере</option><option value="tab">Только на вкладке со звуком</option></select></div><div class="setting-row"><label class="setting-label" for="audioVizOrder"><strong>Порядок частот</strong><p>Где басы, а где высокие частоты</p></label><select id="audioVizOrder" class="select"><option value="inner">Басы у адресной строки</option><option value="outer">Басы по краям</option><option value="ltr">Слева направо: от басов к высоким</option><option value="rtl">Справа налево: от басов к высоким</option><option value="center">Басы по центру каждого блока</option></select></div><div class="setting-row"><label class="setting-label" for="audioVizFade"><strong>Затухание</strong><p>Где полоски становятся бледнее</p></label><select id="audioVizFade" class="select"><option value="out">К краям</option><option value="in">К адресной строке</option><option value="mid">От середины блока к обоим концам</option><option value="ends">К середине блока</option><option value="level">По громкости: тихие бледнее</option><option value="none">Без затухания</option></select></div><div class="setting-row"><label class="setting-label" for="audioVizFadeStrength"><strong>Сила затухания</strong><p>Насколько бледнеют полоски: 0% — почти без разницы, 100% — до полной прозрачности</p></label><span class="range-field"><input type="range" id="audioVizFadeStrength" min="0" max="100" step="5" value="70" aria-describedby="audioVizFadeStrengthValue"><output id="audioVizFadeStrengthValue" for="audioVizFadeStrength">70%</output></span></div><div class="setting-row switch-row"><div class="setting-label" id="audioVizVolumeLabel"><strong>Учитывать громкость</strong><p>Высота полосок следует за громкостью сайта и Windows. Если выключить, полоски показывают только форму звука</p></div><button type="button" class="switch" id="audioVizVolume" role="switch" aria-checked="true" aria-labelledby="audioVizVolumeLabel"><span class="switch-track"></span></button></div><div class="setting-row"><div class="setting-label"><strong>Сбросить визуализацию</strong><p>Вернуть включение, вид, скругление, место показа, порядок частот, затухание, его силу и учёт громкости к значениям по умолчанию</p></div><button type="button" class="button" id="audioVizReset">Сбросить</button></div></section>
<h2 class="section-title">Rooted Design API</h2><section class="panel"><div class="setting-row"><div class="setting-label"><strong>Полная кастомизация</strong><p>Палитра, фон и фото, размеры, вертикальные вкладки, element overrides и customCSS</p></div><a class="button" href="rooted://design" data-go="design">Открыть редактор</a></div></section>
<h2 class="section-title">Браузер и данные</h2><section class="panel"><div class="p6-settings-links"><a class="p6-settings-link" href="rooted://import" data-go="import">'+ic('downloads')+'<span><strong>Импорт данных</strong><br><small>Chrome, Edge, Brave, Firefox и другие</small></span></a><a class="p6-settings-link" href="rooted://hotkeys" data-go="hotkeys">'+ic('automation')+'<span><strong>Горячие клавиши</strong><br><small>Настройка хоткеев для действий</small></span></a></div><div class="setting-row" id="defaultBrowserRow"><div class="setting-label"><strong>Браузер по умолчанию</strong><p id="defaultBrowserText">Проверяем…</p></div><button type="button" class="button" id="defaultBrowserOpen">Сделать основным</button></div><div class="setting-row"><label class="setting-label" for="lastTabClose"><strong>Закрытие последней вкладки</strong><p>Что делать, когда закрывается единственная вкладка окна</p></label><select id="lastTabClose" class="select"><option value="confirm">Закрыть окно, но сначала спросить</option><option value="close">Закрыть окно сразу</option><option value="keep">Оставить новую вкладку</option></select></div><div class="setting-row"><label class="setting-label" for="downloadCollision"><strong>Совпадение имён загрузок</strong><p>До начала скачивания</p></label><select id="downloadCollision" class="select"><option value="rename">Автоименовать</option><option value="ask">Спрашивать</option><option value="overwrite">Перезаписать</option></select></div><div class="setting-row switch-row"><div class="setting-label"><strong>Всегда спрашивать путь</strong><p>Показывать системный диалог сохранения</p></div><button id="downloadAsk" class="switch" role="switch" aria-checked="false"><span class="switch-track"></span></button></div><div class="setting-row"><label class="setting-label" for="logoMode"><strong>Лого окна и панели задач</strong><p>Цвет знака ROOTED в заголовке окна, на панели задач и в Alt+Tab</p></label><select id="logoMode" class="select"><option value="theme">Цвета активной Design-темы</option><option value="custom">Ручные цвета</option><option value="timeOfDay">По времени суток — утро, день, вечер, ночь</option><option value="state">По состоянию — подсветка при загрузках</option></select></div><div class="setting-row" id="logoColorRow" hidden><div class="setting-label"><strong>Ручные цвета лого</strong><p>Применяются только в режиме «Ручные цвета»: отдельно знак R и подложка.</p></div><div class="logo-color-controls"><label>Знак <input id="logoForeground" type="color" value="#b6e9c7"></label><label>Подложка <input id="logoBackground" type="color" value="#131916"></label></div></div><div class="setting-row"><div class="setting-label"><strong>Как работают режимы</strong><p>Коротко: тема, свои цвета, время суток или подсветка загрузок.</p><details class="setting-more"><summary>Подробнее о режимах</summary><p><b>Цвета активной Design-темы</b> — знак и подложка берутся из цветов текущего профиля Дизайна.<br><b>Ручные цвета</b> — вы задаёте два цвета сами в полях ниже.<br><b>По времени суток</b> — палитра меняется сама: ночью (22:00–7:00) синяя, утром (7:00–11:00) тёплая, днём зелёная, вечером (после 16:00) розовая.<br><b>По состоянию</b> — цвета темы, но знак светится голубым, пока идёт хотя бы одна загрузка.</p></details></div><span class="p6-chip">Изменения применяются сразу</span></div></section><h2 id="browser-data" class="section-title">Данные браузера</h2><section class="panel"><button type="button" class="danger-row" id="clearHistory">'''+ic('trash')+'<span>Очистить историю посещений</span>'+ic('chevron')+'''</button><button type="button" class="danger-row" id="clearBookmarks">'''+ic('trash')+'<span>Удалить все закладки</span>'+ic('chevron')+'''</button></section><footer class="about"><img id="aboutLogo" width="40" height="40" alt=""><div class="about-copy">Rooted<p id="ver"></p></div><button type="button" id="resetAppearance" class="quiet-button">Сбросить оформление</button></footer>'''
settings=settings.replace("'+ic('downloads')+'",ic('downloads')).replace("'+ic('automation')+'",ic('automation'))
settings='<h2 class="section-title">Личное</h2><section class="panel"><div class="setting-row"><label class="setting-label" for="displayName"><strong>Как к вам обращаться</strong><p>Имя или никнейм в приветствии и обращениях ИИ</p></label><input id="displayName" class="select" maxlength="80" placeholder="Ваше имя" autocomplete="nickname"></div><div class="setting-row"><label class="setting-label" for="motion"><strong>Анимация панелей и меню</strong><p>Меню, загрузки, щиты, подтверждение закрытия и полоса сессии (Джинн у полосы — «круг → полоса»). Системное уменьшение движения имеет приоритет</p></label><select id="motion" class="select"><option value="genie">Джинн (по умолчанию)</option><option value="fade">Растворение</option><option value="slide">Выезд</option><option value="none">Без анимации</option></select></div><p id="personalStatus" role="status" style="padding:0 20px 12px"></p></section>'+settings
settings='<h2 class="section-title">ИИ-помощник</h2><section class="panel"><div class="setting-row"><div class="setting-label"><strong>Подключения и модели</strong><p>Custom providers, API-формат, контекст и возможности</p></div><a class="button" href="rooted://app/providers.html" data-go="providers">Настроить</a></div><div class="setting-row"><div class="setting-label"><strong>MCP-серверы</strong><p>GitHub, почта, Telegram, Discord, Steam, Z Code и свои инструменты для ИИ</p></div><a class="button" href="#s-mcp" data-snav-jump="s-mcp">Открыть</a></div><div class="setting-row"><div class="setting-label"><strong>Вид ИИ-чата</strong><p>Карточки с превью — в разделе «Оформление»</p></div><a class="button" href="#aiChatStyle" data-snav-jump="s-appearance" id="aiStyleJump">Выбрать</a></div><div class="setting-row switch-row"><div class="setting-label" id="aiSmoothTextLabel"><strong>Плавный вывод ответа</strong><p>Текст появляется по словам с ровной скоростью, без рывков. При уменьшении движения выводится без анимации</p></div><button type="button" class="switch" id="aiSmoothText" role="switch" aria-checked="true" aria-labelledby="aiSmoothTextLabel"><span class="switch-track"></span></button></div><div class="setting-row switch-row"><div class="setting-label" id="aiFollowupsLabel"><strong>Подсказки следующего вопроса</strong><p>2–3 коротких вопроса под последним ответом. Выбор стрелками и Enter или щелчком</p></div><button type="button" class="switch" id="aiFollowups" role="switch" aria-checked="true" aria-labelledby="aiFollowupsLabel"><span class="switch-track"></span></button></div><div class="setting-row"><div class="setting-label"><strong>Быстрые действия</strong><p>Карточки на пустом чате, связанные с текущей страницей</p></div><div class="rooted-multi ai-quick-picker" id="aiQuickActions" role="group" aria-label="Быстрые действия"><label><input type="checkbox" data-quick="summary">Выделить главное</label><label><input type="checkbox" data-quick="translate">Перевести страницу</label><label><input type="checkbox" data-quick="find">Найти на странице</label><label><input type="checkbox" data-quick="compare">Сравнить вкладки</label><label><input type="checkbox" data-quick="look">Посмотреть вместе</label><label><input type="checkbox" data-quick="explain">Объяснить простыми словами</label><label><input type="checkbox" data-quick="skills">Мои навыки</label></div></div><div class="setting-row"><div class="setting-label"><strong>Голосовой ввод</strong><p id="aiVoiceStatus">Расшифровка идёт на этом компьютере, аудио никуда не отправляется. Модель распознавания скачивается один раз</p></div><div class="ai-voice-controls"><select class="select" id="aiVoiceModel" data-search="off"><option value="small">Точнее · whisper small, 181 МБ</option><option value="base">Быстрее · whisper base, 57 МБ</option></select><button type="button" class="button" id="aiVoiceDownload">Скачать модель</button><button type="button" class="quiet-button" id="aiVoiceRemove" hidden>Удалить модель</button></div></div><div class="setting-row"><label class="setting-label" for="aiVoiceLang"><strong>Язык речи</strong><p>«Авто» определяет язык сам, явный выбор точнее на коротких фразах</p></label><select class="select" id="aiVoiceLang" data-search="off"><option value="auto">Авто</option><option value="ru">Русский</option><option value="en">English</option></select></div><div class="setting-row switch-row"><div class="setting-label" id="aiVoiceReviewLabel"><strong>Проверять текст перед отправкой</strong><p>Расшифровка голосового сначала встаёт в поле ввода для правки</p></div><button type="button" class="switch" id="aiVoiceReview" role="switch" aria-checked="false" aria-labelledby="aiVoiceReviewLabel"><span class="switch-track"></span></button></div></section>'+settings
settings='<h2 class="section-title">Автоматизация и расширения</h2><section class="panel"><div class="p6-settings-links"><a class="p6-settings-link" href="rooted://automation" data-go="automation">'+ic('automation')+'<span><strong>Automation API</strong><br><small>WebSocket, JSON-RPC и CDP</small></span></a><a class="p6-settings-link" href="rooted://modules" data-go="modules">'+ic('modules')+'<span><strong>Модули</strong><br><small>Разрешения, настройки и журнал</small></span></a></div></section><div id="moduleSettingsRoot" hidden><h2 class="section-title">Настройки модулей</h2><div class="p6-stack" id="settingsModuleSections"></div></div>'+settings
settings += (WORK/'notification-settings.html').read_text(encoding='utf-8')
# Variant C: группировка настроек в категории с под-сайдбаром. Внутренний HTML
# фрагментов не меняется (все id/селекторы/тексты на месте), меняется только
# порядок и обёртки: под-сайдбар + 5 групп-якорей. Порядок — по частоте.
def settings_group(id, label, body):
  return '<section class="settings-group" id="'+id+'" aria-label="'+html.escape(label)+'"><div class="settings-group-head"><p class="settings-group-kicker">'+html.escape(label)+'</p></div>'+body+'</section>'
def settings_subnav():
  items=(('s-main','Основное','search'),('s-appearance','Внешний вид','palette'),('s-ai','ИИ и модули','automation'),('s-mcp','MCP-серверы','modules'),('s-browser','Загрузки и данные','downloads'),('s-danger','Сброс','trash'))
  links=''.join('<a class="settings-subnav-link" href="#'+i+'" data-snav="'+i+'">'+ic(icon)+'<span>'+label+'</span></a>' for i,label,icon in items)
  return '<aside class="settings-subnav" aria-label="Категории настроек"><div class="settings-subnav-search"><label class="search-field">'+ic('search')+'<span class="sr-only">Поиск по настройкам</span><input id="settingsSearch" type="search" placeholder="Поиск по настройкам" autocomplete="off" spellcheck="false"></label></div><nav class="settings-subnav-list" aria-label="Категории">'+links+'</nav><p class="settings-subnote">Настройки сохраняются сразу.</p><p class="settings-subempty" id="settingsEmpty" role="status" hidden>Ничего не найдено. Попробуйте другой запрос.</p></aside>'
_markers=['<h2 class="section-title">Автоматизация и расширения</h2>','<h2 class="section-title">ИИ-помощник</h2>','<h2 class="section-title">Личное</h2>','<h2 class="section-title">Поиск</h2>','<h2 class="section-title">Страницы ошибок</h2>','<h2 class="section-title">Оформление</h2>','<h2 class="section-title">Rooted Design API</h2>','<h2 class="section-title">Браузер и данные</h2>','<h2 id="browser-data"','<h2 class="section-title" id="notifications-title">']
_pos=[settings.index(m) for m in _markers]
assert len(_pos)==len(_markers),'settings headings changed; update settings_layout markers'
_head=settings[:_pos[0]]
_frags={key:settings[_pos[i]:_pos[i+1] if i+1<len(_pos) else len(settings)] for i,key in enumerate(['auto','ai','personal','search','errors','appearance','designapi','browser','danger','notify'])}
MCP_HTML='<h2 class="section-title" id="mcp">MCP-серверы</h2><section class="panel mcp-settings" id="mcpSettings"><div class="setting-row"><div class="setting-label"><strong>Инструменты для ИИ</strong><p>Model Context Protocol: GitHub, почта, Telegram, Discord, Steam, Z Code или свой сервер. Ключи шифруются DPAPI и не показываются странице и модели.</p></div><button type="button" class="button" id="mcpAddCustom">Свой сервер</button></div><p class="p6-note warning" id="mcpNode" hidden>Для пресетов через npx нужен Node.js — установите с nodejs.org и перезапустите ROOTED.</p><div id="mcpList" class="mcp-list" aria-live="polite"></div><p class="mcp-subtitle">Готовые подключения</p><div id="mcpPresets" class="mcp-presets"></div><form id="mcpForm" class="mcp-form-panel" hidden><h3 id="mcpFormTitle">MCP</h3><div id="mcpPresetBox"><div id="mcpPresetInfo" class="mcp-preset-info"></div><div id="mcpPresetFields"></div></div><div id="mcpCustomBox"><label class="mcp-form-field"><span>Имя *</span><input class="p6-field" id="mcpName" maxlength="80" autocomplete="off"></label><div class="mcp-radio" role="radiogroup" aria-label="Транспорт"><label><input type="radio" name="transport" value="stdio" checked> Локальная команда (stdio)</label><label><input type="radio" name="transport" value="http"> Удалённый HTTP</label></div><div id="mcpStdioBox"><label class="mcp-form-field"><span>Команда *</span><input class="p6-field" id="mcpCommand" placeholder="npx, node, uvx или путь к .exe" spellcheck="false" autocomplete="off"></label><label class="mcp-form-field"><span>Аргументы — по одному в строке</span><textarea class="p6-field" id="mcpArgs" rows="3" spellcheck="false" placeholder="-y&#10;@scope/server@1.0.0"></textarea></label><div class="mcp-kv-head"><span>Переменные окружения</span><button type="button" class="quiet-button" id="mcpAddEnv">+ добавить</button></div><div id="mcp-env"></div></div><div id="mcpHttpBox" hidden><label class="mcp-form-field"><span>URL *</span><input class="p6-field" id="mcpUrl" placeholder="https://example.com/mcp" spellcheck="false" autocomplete="off"></label><div class="mcp-kv-head"><span>Заголовки</span><button type="button" class="quiet-button" id="mcpAddHeader">+ добавить</button></div><div id="mcp-headers"></div></div></div><label class="mcp-form-field"><span>Спрашивать подтверждение</span><select class="select" name="confirm"><option value="writes">Для изменяющих действий</option><option value="all">Для всех вызовов</option><option value="none">Не спрашивать</option></select></label><label class="mcp-consent-row"><input type="checkbox" id="mcpConsent"><span id="mcpConsentText">Разрешаю ROOTED запускать этот MCP-сервер.</span></label><div class="p6-actions"><button type="submit" class="button primary">Сохранить и проверить</button><button type="button" class="quiet-button" id="mcpCancel">Отмена</button></div></form><p class="mcp-status" id="mcpStatus" role="status" hidden></p></section>'
SETTINGS_SEARCH='<label class="search-field">'+ic('search')+'<span class="sr-only">Поиск по настройкам</span><input id="settingsSearch" type="search" placeholder="Поиск по настройкам" autocomplete="off" spellcheck="false"></label>'
settings_tabs='<nav class="settings-tabs" aria-label="Категории настроек">'+''.join('<a href="#'+i+'" data-snav="'+i+'">'+label+'</a>' for i,label,icon in SETTINGS_CATEGORIES)+'</nav>'
settings=(_head+'<div class="settings-layout">'+settings_tabs+'<p class="settings-empty settings-subempty" id="settingsEmpty" role="status" hidden>Ничего не найдено. Попробуйте другой запрос.</p><div class="settings-content">'
 +settings_group('s-main','Основное',_frags['personal']+_frags['search']+_frags['errors'])
 +settings_group('s-appearance','Внешний вид',_frags['appearance']+_frags['designapi'])
 +settings_group('s-ai','ИИ и модули',_frags['ai']+_frags['auto']+_frags['notify'])
 +settings_group('s-mcp','MCP-серверы',MCP_HTML)
 +settings_group('s-browser','Загрузки и данные',_frags['browser'])
 +settings_group('s-danger','Сброс',_frags['danger'])
 +'</div></div>')
(UI/'settings.html').write_text(section('Настройки','Небольшие детали. Ваш характер.',settings,'settings',SETTINGS_SEARCH).replace('</body>',script((WORK/'phase6.js').read_text(encoding='utf-8'))+script((WORK/'mcp-settings.js').read_text(encoding='utf-8'))+'</body>'),encoding='utf-8')
import_body='''<section class="import-intro"><div class="import-intro-copy"><p class="eyebrow">ЛОКАЛЬНЫЙ ПЕРЕНОС</p><h2>Перенесите данные в Rooted</h2><p>Выберите данные для переноса, а затем браузеры и профили, из которых их нужно импортировать.</p></div><div class="import-glyph" aria-hidden="true"><span>R</span><i>→</i><b>●</b></div></section><section class="import-type-picker"><div><strong>1. Что импортировать</strong><small>Этот выбор применяется ко всем отмеченным профилям.</small></div><div class="import-global-types rooted-multi" role="group" aria-label="Что импортировать"><label><input type="checkbox" data-import-type="bookmarks" checked>Закладки</label><label><input type="checkbox" data-import-type="history" checked>История</label><label><input type="checkbox" data-import-type="cookies" checked>Cookies</label><label><input type="checkbox" data-import-type="passwords">Пароли</label></div></section><section class="import-command"><div><strong>2. Откуда импортировать</strong><span id="importSummary">Ищем установленные браузеры…</span></div><div class="p7-toolbar"><button class="quiet-button" id="importRefresh">Обновить</button><button class="button" id="importHtml">HTML-закладки</button><button class="button primary" id="importStart">Начать импорт</button></div></section><div id="importNotice" class="p6-note warning import-warning" hidden></div><div id="importBrowsers" class="import-grid" aria-live="polite"></div><div id="importProgress" class="import-progress" hidden><div class="import-progress-head"><strong>Импортируем данные</strong><span>Не закрывайте Rooted</span></div><progress max="100"></progress><span>Подготовка…</span></div><div id="importResult" class="import-result" hidden></div>'''
import_body += '''<section class="panel" style="margin-top:24px"><h2>Защищённые данные: cookies v20 и пароли</h2><p>Исходный браузер может сам разрешить перенос — без изменения его защиты. Cookies содержат доступ к аккаунтам, поэтому переносите только свой профиль.</p><ol><li><a class="button" href="rooted://app/rooted-transfer-extension.zip" download>Скачать расширение переноса</a>. Распакуйте ZIP, в исходном Chrome / Edge / Brave откройте страницу расширений, включите режим разработчика и выберите «Загрузить распакованное». Выберите папку с manifest.json.</li><li>Нажмите значок расширения ROOTED, подтвердите перенос и задайте отдельный пароль для зашифрованного файла.</li><li>Здесь нажмите «Файл cookies» и введите тот же пароль. После завершения удалите файл переноса и расширение.</li></ol><p>Для паролей: откройте штатный менеджер паролей исходного браузера → экспорт CSV. Этот CSV не зашифрован: не отправляйте его никому и удалите после импорта.</p><div class="p7-toolbar"><button class="button" id="importCookieTransfer">Файл cookies</button><button class="button" id="importPasswordsCsv">CSV паролей</button></div><p class="pm-muted">Изолированные cookies не превращаются в обычные. Некоторые сайты привязывают сессию к устройству и потребуют повторный вход. Local Storage, IndexedDB и ключи устройства не переносятся.</p></section>'''
(UI/'import.html').write_text(section('Импорт данных','Закладки, история, cookies и защищённые пароли из установленных браузеров.',import_body,'import'),encoding='utf-8')
hotkeys_body='''<section class="hotkey-add"><div><strong>Добавить своё сочетание</strong><small>Одно действие может иметь несколько комбинаций.</small></div><select id="hotkeyAddAction" aria-label="Действие"></select><button class="hotkey-capture" id="hotkeyAddCapture" type="button">Нажать комбинацию</button></section><div class="p7-toolbar"><label class="search-field hotkey-search">'''+ic('search')+'''<span class="sr-only">Поиск действия</span><input id="hotkeySearch" type="search" placeholder="Найти действие"></label><button class="button" id="hotkeyResetAll">Сбросить всё</button></div><div id="hotkeyConflict" class="status" hidden></div><div id="hotkeyTable" class="hotkey-table" aria-live="polite"></div>'''
(UI/'hotkeys.html').write_text(section('Горячие клавиши','Полная таблица действий браузера с мгновенным применением.',hotkeys_body,'hotkeys'),encoding='utf-8')
menu='<div class="popup-body"><header class="menu-head">'+brand()+'<button type="button" class="icon-button" id="menuClose" aria-label="Закрыть меню">'+ic('close')+'</button></header><nav class="menu-items" aria-label="Меню браузера">'
for key,label,icon,shortcut in [('newtab','Новая вкладка','plus','Ctrl T'),('newwindow','Новое окно','window','Ctrl N'),('newprivate','Новое приватное окно','shield','Ctrl Shift N'),('history','История','history',''),('bookmarks','Закладки','bookmark',''),('passwords','Пароли','shield',''),('downloads','Загрузки','downloads',''),('automation','Automation API','automation',''),('modules','Модули','modules',''),('design','Дизайн','palette',''),('settings','Настройки','settings','')]:
 if key=='history':menu+='<div class="menu-sep"></div>'
 menu+='<button class="menu-item" type="button" data-act="'+key+'">'+ic(icon)+'<span>'+label+'</span>'+('<kbd>'+shortcut+'</kbd>' if shortcut else '')+'</button>'
menu+='</nav><footer class="menu-footer"><button class="menu-item" type="button" data-act="clearhistory">'+ic('trash')+'<span>Очистить историю</span></button></footer></div>'
(UI/'menu.html').write_text(document('Меню',menu,'menu','popup menu panel-boot-closed'),encoding='utf-8')
error_body='''<main id="pageError" class="error-overlay" data-error-kind="other" data-error-code="0"><section class="error-card"><div id="errorIcon" class="error-symbol" aria-hidden="true">!</div><div class="error-content"><p class="error-kicker">ROOTED · ОШИБКА ЗАГРУЗКИ</p><h1 id="errorTitle">Не удалось открыть страницу</h1><p id="errorDescription" class="error-description">Проверьте соединение и повторите попытку.</p><div class="error-address"><span>Адрес</span><p id="errorUrl" class="error-url"></p></div><div id="errorActions" class="error-actions"><button class="button primary" id="errorRetry" type="button">Повторить попытку</button></div><details id="errorDetails"><summary>Технические подробности</summary><div class="error-technical"><code id="errorCode"></code><p id="errorText"></p></div></details></div></section></main>'''
error_js=r'''(()=>{const $=id=>document.getElementById(id);const map={offline:["Нет подключения к интернету","ROOTED не видит сеть. Проверьте подключение и повторите попытку.","↯"],dns:["Не удалось найти сайт","Проверьте адрес. Возможно, DNS-сервер временно недоступен.","?"],timeout:["Сайт отвечает слишком долго","Сервер не успел ответить. Попробуйте ещё раз через несколько секунд.","◷"],tls:["Соединение не защищено","Сертификат сайта недействителен или соединение было перехвачено.","◇"],connection:["Не удалось подключиться","Сайт отклонил соединение или временно недоступен.","↻"],blocked:["Загрузка заблокирована","Запрос остановлен политикой безопасности или сетевым фильтром.","⊘"],http:["Сервер вернул ошибку","Сайт ответил ошибкой HTTP. Повторите попытку позже.","5××"],other:["Не удалось открыть страницу","Проверьте соединение и повторите попытку.","!"]};const httpCopy={400:["Некорректный запрос","Сервер не смог обработать запрос (HTTP 400)."],401:["Требуется авторизация","Сервер требует вход или другие данные авторизации (HTTP 401)."],403:["Доступ запрещён","Сервер отказал в доступе к странице (HTTP 403)."],404:["Страница не найдена","Сервер не нашёл запрошенную страницу (HTTP 404)."],408:["Запрос занял слишком много времени","Сервер прекратил ожидание запроса (HTTP 408)."],429:["Слишком много запросов","Сервер временно ограничил частоту запросов (HTTP 429)."],500:["Ошибка на стороне сайта","Сервер столкнулся с внутренней ошибкой (HTTP 500)."],502:["Ошибка промежуточного сервера","Шлюз получил некорректный ответ от сайта (HTTP 502)."],503:["Сервис временно недоступен","Сервер временно не может обработать запрос (HTTP 503)."],504:["Сайт отвечает слишком долго","Шлюз не дождался ответа сервера (HTTP 504)."]};function kind(code,text,http){if(code===-379||http>=400)return"http";if(code===-106)return"offline";if([-105,-137,-138].includes(code))return"dns";if([-7,-118].includes(code))return"timeout";if(code<=-200&&code>=-299)return"tls";if([-100,-101,-102,-111,-130].includes(code))return"connection";if([-20,-21,-22,-30].includes(code)||/block|denied/i.test(text))return"blocked";return"other"}function show(e){const k=kind(Number(e.code),e.text||"",Number(e.httpStatus)||0),copy=k==="http"?(httpCopy[Number(e.httpStatus)]||map.http):map[k];document.documentElement.dataset.rootedScope="error"+k[0].toUpperCase()+k.slice(1);const root=$("pageError");root.dataset.errorKind=k;root.dataset.errorCode=String(e.code);$("errorTitle").textContent=copy[0];$("errorDescription").textContent=copy[1];$("errorIcon").textContent=k==="http"&&e.httpStatus?String(e.httpStatus):copy[2];$("errorUrl").textContent=e.url||"";$("errorCode").textContent=e.httpStatus?`HTTP ${e.httpStatus} · CEF ${e.code}`:`Код CEF ${e.code}`;$("errorText").textContent=e.text||"";window.RootedDesign?.apply?.(window.RootedDesign.get());}window.__rootedEvent=e=>{if(typeof e==="string")try{e=JSON.parse(e)}catch{return}if(e?.type==="pageError")show(e)};$("errorRetry").onclick=()=>RootedUI.send({cmd:"errorRetry"});})();'''
(UI/'error.html').write_text(document('Ошибка загрузки',error_body,'error','error-page').replace('</body>',script(error_js)+'</body>'),encoding='utf-8')
# r8955: session restore is a docked full-width bar (see SessionRect in shell.cc).
session_body='<div class="session-bar" role="region" aria-labelledby="sessionTitle" aria-describedby="sessionNote"><div class="session-icon" aria-hidden="true">'+ic('session-tabs')+'</div><div class="session-copy"><h1 id="sessionTitle">Продолжим с того же места?</h1><p id="sessionNote"><span id="count">?</span> <span id="countWord">вкладок</span><span id="sessionHosts"></span><span class="session-hint"> · текущая новая вкладка закроется после восстановления</span></p></div><div class="session-sites" id="sessionSites" aria-hidden="true"></div><div class="session-actions"><button class="button quiet-button" id="no" type="button">Не сейчас</button><button class="button primary" id="yes" type="button">Восстановить</button></div></div>'
# 8.9.10.12: OSR motion engine (active only with ?osr=1, see shell.cc ShowSessionPrompt).
session_body+=script((WORK/'session-osr.js').read_text(encoding='utf-8'))
(UI/'session.html').write_text(document('Восстановить прошлую сессию?',session_body,'session','popup session-sheet session-banner'),encoding='utf-8')
# Closing the last window cancels running downloads (shell.cc ShowCloseConfirm):
# ?downloads=N on creation, {"type":"confirmClose","downloads":N} on reuse.
confirm_js=r'''(()=>{const note=document.getElementById("downloadsNote"),out=document.getElementById("downloads");if(!note||!out)return;const show=v=>{const n=Math.floor(Number(v));note.hidden=!(Number.isFinite(n)&&n>0);out.textContent=note.hidden?"0":String(n)};show(new URLSearchParams(location.search).get("downloads"));const prev=window.__rootedEvent;window.__rootedEvent=json=>{if(prev)prev(json);try{const e=typeof json==="string"?JSON.parse(json):json;if(e?.type==="confirmClose")show(e.downloads)}catch(_){}}})();'''
for page,title,subtitle,yes,no,icon in [('confirm','Закрыть браузер?','Открыто вкладок: <span id="count">?</span>. Все они будут закрыты.<span id="downloadsNote" hidden> Незавершённых загрузок: <span id="downloads">0</span> — они будут отменены.</span>','Закрыть','Отмена','window')]:
 body='<div class="popup-body"><div class="popup-head"><div class="popup-symbol">'+ic(icon)+'</div><div class="popup-copy"><h1>'+title+'</h1><p>'+subtitle+'</p></div></div><div class="dialog-actions"><button class="button" id="no" type="button">'+no+'</button><button class="button '+('primary' if page=='session' else 'danger')+'" id="yes" type="button">'+yes+'</button></div></div>'
 (UI/(page+'.html')).write_text(document(title,body,page,'popup'+(' session-sheet panel-boot-closed' if page=='session' else '')).replace('</body>',script(confirm_js)+'</body>'),encoding='utf-8')
for section_name in ['history','bookmarks']:
 (UI/(section_name+'.html')).write_text('<!doctype html><html lang="ru"><head><meta charset="utf-8"><title>'+section_name+'</title>'+script("location.replace(location.protocol==='rooted:'?'rooted://app/data.html?tab="+section_name+"':'data.html?tab="+section_name+"');")+'</head><body></body></html>',encoding='utf-8')
# Existing new-tab visuals are unchanged. Only the native/preview adapter and shared appearance are added.
newtab=(WORK/'newtab-base.html').read_text(encoding='utf-8')
needle="const native = typeof window.cefQuery === 'function';"
assert needle in newtab
newtab=newtab.replace(needle,"if (window.__ROOTED_APPEARANCE_BRIDGE__) return;\n      const native = window.RootedUI.native || window.RootedUI.preview;\n      const nativeQuery = o => { if (window.RootedUI.preview) { window.RootedUI.query(JSON.parse(o.request)).then(o.onSuccess,()=>o.onFailure?.()); } else window.cefQuery(o); };")
newtab=newtab.replace('window.cefQuery({','nativeQuery({')
needle='let prefs = readPrefs();';assert needle in newtab
newtab=newtab.replace(needle,needle+"\n      addEventListener('rooted-appearance', e=>{ if(!THEMES.includes(e.detail?.theme)||!ACCENTS.includes(e.detail?.accent))return; prefs.theme=e.detail.theme; prefs.accent=e.detail.accent; applyAppearance(); });")
needle="document.querySelectorAll('[data-storage-notice]').forEach((el) => { el.hidden = ok; });";assert needle in newtab
newtab=newtab.replace(needle,needle+"\n        window.RootedUI.setAppearance({theme:prefs.theme,accent:prefs.accent});")
needle="document.querySelectorAll('.native-link').forEach((link) => link.addEventListener('click', (event) => {";assert needle in newtab
newtab=newtab.replace(needle,needle+"\n        if(window.RootedUI.preview){event.preventDefault();window.RootedUI.send({cmd:'navigate',url:link.getAttribute('href')});return;}")
newtab=newtab.replace('</head>',script(common)+'</head>',1)
(UI/'newtab.html').write_text(newtab,encoding='utf-8')
chrome='''<div id="tabstrip"><div id="tabswrap"><div id="tabs" role="tablist" aria-label="Открытые вкладки"></div>'''+button('newtab','plus','Новая вкладка (Ctrl+T)')+'''</div><div id="wincontrols">'''+button('menubtn','menu','Меню')+button('minbtn','minimize','Свернуть')+button('maxbtn','maximize','Развернуть')+button('closebtn','close','Закрыть')+'''</div></div><div id="toolbar">'''+button('back','back','Назад (Alt+←)')+button('forward','forward','Вперёд (Alt+→)')+button('reload','reload','Обновить (F5)')+'''<div id="url-wrap">'''+button('security-icon','globe','Схема соединения',True)+'''<input id="omnibox" aria-label="Адрес или поисковый запрос" spellcheck="false" autocomplete="off" placeholder="Адрес или поисковый запрос"><span id="zoom-indicator" role="status" aria-live="polite" hidden>100%</span>'''+button('star','star','В закладки',True)+'''</div>'''+button('shieldsbtn','shield','Блокировщик — реклама и трекеры')+button('downloadsbtn','downloads','Загрузки')+'<button type="button" id="aibtn" title="ИИ-помощник (Ctrl+Shift+A)" aria-label="ИИ-помощник">AI</button>'+'''</div><div id="bookmarksbar" aria-label="Панель закладок"></div><script src="app.js"></script><script src="omnibox-core.js"></script><script src="omnibox.js"></script>'''
(UI/'index.html').write_text('<!doctype html><html lang="ru"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>Rooted</title><link rel="stylesheet" href="app.css">'+script(common)+'</head><body class="chrome">'+chrome+'</body></html>',encoding='utf-8')
(UI/'app.css').write_text(css+'\n'+(WORK/'chrome.css').read_text(encoding='utf-8'),encoding='utf-8');shutil.copy(WORK/'app.js',UI/'app.js')
for name in ['logo-round.png','logo-strip.png']:shutil.copy(WORK/'assets'/name,UI/name)
# Theme preset media. Videos are stored as base64 text in the source tree (the
# repo is pushed as text) and decoded into real WebM files for rooted://app/.
for media in sorted((WORK/'assets'/'media').glob('*')):
 if media.suffix=='.b64':(UI/media.stem).write_bytes(base64.b64decode(media.read_text(encoding='ascii')))
 else:shutil.copy(media,UI/media.name)
for name in ['omnibox-core.js','omnibox-worker.js','omnibox.js','omnibox-popup.html','omnibox-popup.js','omnibox.css','downloads.js','password-manager.css','password-manager.js','password-fill.js','ai.html','ai.js','ai-views.js','ai-compose.js','api-contract.generated.js','ai-core.js','ai-runtime.js','agent-runtime.js','ai-state.js','model-catalog.js','model-picker.js','chat-view.js','drilldown.js','lightbox.js','downloads-popup.html','shields-popup.html','providers.html','providers.css','providers.js','greeting.js','design.html','design-page.js']:
 shutil.copy(WORK/name,UI/name)
(UI/'common.js').write_text(common,encoding='utf-8')
# ai.css = base panel + shared chat features + one file per «Вид ИИ-чата»
# (rooted://app serves a fixed file list, so the views ship inside ai.css).
# ai-views.css: layout shared by all views (ai-views.js skeletons, popovers, resets).
ai_css=(WORK/'ai.css').read_text(encoding='utf-8')+'\n'+(WORK/'ai-features.css').read_text(encoding='utf-8')+'\n'+(WORK/'ai-views.css').read_text(encoding='utf-8')
for _k,_v in AI_STYLES[1:]:
 _f=WORK/('ai-style-'+_k+'.css');assert _f.is_file(),'missing '+_f.name
 ai_css+='\n/* ---- Вид ИИ-чата: '+_v+' ('+_k+') ---- */\n'+_f.read_text(encoding='utf-8')
(UI/'ai.css').write_text(ai_css,encoding='utf-8')
# UI v2: «Подключения ИИ» lives in the same shell as the other service pages
# (one sidebar, breadcrumbs, Ctrl K); providers.js keeps every id it uses.
prov=(UI/'providers.html').read_text(encoding='utf-8')
for a,b in [('<html lang="ru">','<html lang="ru" data-ui="v2">'),
 ('<link rel="stylesheet" href="app.css">','<link rel="preload" href="rooted://app/inter-rooted.woff2" as="font" type="font/woff2" crossorigin><link rel="stylesheet" href="app.css">'),
 ('<body class="providers-page">','<body class="providers-page" data-page="providers">'+sidebar('providers')+'<main class="page-main providers-shell"><div class="page-inner"><header class="page-header"><nav class="page-crumbs" aria-label="Путь"><a href="rooted://settings#s-ai">Настройки</a>'+ic('chevron').replace('data-icon','class="crumb-sep" data-icon')+'<span aria-current="page">Подключения ИИ</span></nav><h1 id="pageTitle">Подключения ИИ</h1><p id="pageSubtitle">Облачные API и локальные серверы для панели ИИ — ваши ключи, ваш выбор.</p></header>'),
 ('<dialog id="deleteDialog">','</div></main><dialog id="deleteDialog">'),
 ('</body>',PALETTE+'</body>')]:
 assert prov.count(a)==1,'providers.html: '+a
 prov=prov.replace(a,b)
(UI/'providers.html').write_text(prov,encoding='utf-8')
# Read/validate ALL inputs before touching the previously delivered archive.
# Build in memory and atomically replace: missing/unreadable sources must never
# turn a working extension ZIP into an empty ZIP.
transfer_source=WORK.parent/'transfer-extension'
transfer_files={p.name:p.read_bytes() for p in sorted(transfer_source.iterdir()) if p.is_file()}
required={'manifest.json','open.js','transfer.html','transfer.js','transfer.css'}
if not required.issubset(transfer_files):
 raise SystemExit('Transfer extension sources missing: '+', '.join(sorted(required-transfer_files.keys())))
json.loads(transfer_files['manifest.json'])
transfer_buffer=io.BytesIO()
with zipfile.ZipFile(transfer_buffer,'w',zipfile.ZIP_DEFLATED) as transfer_zip:
 for name,data in transfer_files.items():
  info=zipfile.ZipInfo(name,date_time=(2026,1,1,0,0,0));info.compress_type=zipfile.ZIP_DEFLATED
  info.external_attr=0o100644 << 16
  transfer_zip.writestr(info,data)
transfer_temp=UI/'rooted-transfer-extension.zip.tmp'
try:
 transfer_temp.write_bytes(transfer_buffer.getvalue())
 transfer_temp.replace(UI/'rooted-transfer-extension.zip')
finally:
 if transfer_temp.exists(): transfer_temp.unlink()

# Native-only page agent. It is deliberately not served by rooted:// or exposed to modules.
password_agent=(WORK/'password-page-agent.js').read_text(encoding='utf-8')
assert ')ROOTEDPAGE"' not in password_agent
(OUT/'src').mkdir(parents=True,exist_ok=True)
# Segment like dom_tools: a single raw literal trips MSVC C2026 past ~64K.
pa_segments=['#pragma once\ninline constexpr char kPasswordPageAgent[] =\n']
for i in range(0,len(password_agent),2048):pa_segments.append('R"ROOTEDPAGE('+password_agent[i:i+2048]+')ROOTEDPAGE"\n')
pa_segments.append(';\n')
(OUT/'src'/'password_agent.generated.h').write_text(''.join(pa_segments),encoding='utf-8')
# H.264/AAC compatibility shim (docs/MEDIA-CODECS-PLAN.md §5), evaluated by
# codec_renderer.cc only on the configured sites. Segmented for MSVC C2026.
codec_shim=(WORK/'codec-shim.js').read_text(encoding='utf-8')
assert ')ROOTEDPAGE"' not in codec_shim and len(codec_shim)<60000, 'codec-shim.js'
cs_segments=['#pragma once\ninline constexpr char kCodecShim[] =\n']
for i in range(0,len(codec_shim),2048):cs_segments.append('R"ROOTEDPAGE('+codec_shim[i:i+2048]+')ROOTEDPAGE"\n')
cs_segments.append(';\n')
(OUT/'src'/'codec_shim.generated.h').write_text(''.join(cs_segments),encoding='utf-8')
# Same document/design pipeline as other internal pages, including pretty hosts.
# Password data still bypasses preview, modules and the public automation API.
password_body=(WORK/'password-manager.html').read_text(encoding='utf-8')
password_page=document('Пароли',sidebar('passwords')+password_body,'passwords')
password_page=password_page.replace('</head>','<link rel="stylesheet" href="/password-manager.css"><meta name="referrer" content="no-referrer"></head>')
password_page=password_page.replace('</body>','<script src="/password-manager.js"></script></body>')
(UI/'password-manager.html').write_text(password_page,encoding='utf-8')
# Pretty hosts (rooted://design/) are separate origins from rooted://app.
# Keep Design Center self-contained so CSS/runtime survive cross-host CSP.
design=(WORK/'design.html').read_text(encoding='utf-8')
design=re.sub(r'<aside class="sidebar">.*?</aside>',lambda m:sidebar('design'),design,count=1,flags=re.S)
design=design.replace('<html lang="ru">','<html lang="ru" data-ui="v2">',1)
design=design.replace('<link rel="stylesheet" href="rooted://app/app.css">','<link rel="preload" href="rooted://app/inter-rooted.woff2" as="font" type="font/woff2" crossorigin><style>'+css+'</style>')
design=design.replace('</body>',PALETTE+'</body>',1)
design=design.replace('<script src="rooted://app/common.js"></script>',script(common))
design=design.replace('<script src="rooted://app/design-page.js"></script>',script((WORK/'design-page.js').read_text(encoding='utf-8')))
assert 'rooted://app/app.css' not in design and 'rooted://app/common.js' not in design and 'rooted://app/design-page.js' not in design
(UI/'design.html').write_text(design,encoding='utf-8')
# Downloadable Rooted Design API documentation bundle.
docs=WORK.parent/'docs'
shutil.copy(docs/'ROOTED-DESIGN-API.md',UI/'rooted-design-api.md')
shutil.copy(docs/'rooted-design-theme.schema.json',UI/'rooted-design-theme.schema.json')
shutil.copy(docs/'AUTOMATION-API.md',UI/'rooted-automation-api.md')
shutil.copy(docs/'MODULE-API.md',UI/'rooted-module-api.md')
shutil.copy(docs/'rooted-module-manifest.schema.json',UI/'rooted-module-manifest.schema.json')

if (WORK.parent/'ui'/'automation-openapi.json').resolve() != (UI/'automation-openapi.json').resolve():
 shutil.copy(WORK.parent/'ui'/'automation-openapi.json',UI/'automation-openapi.json')
# Do not leak checkout mtimes or platform-specific file attributes into the archives.
def add_doc(archive,source,name):
 info=zipfile.ZipInfo(name,date_time=(2026,1,1,0,0,0))
 info.create_system=3
 info.external_attr=0o100644 << 16
 info.compress_type=zipfile.ZIP_DEFLATED
 archive.writestr(info,source.read_bytes())
with zipfile.ZipFile(UI/'phase6-docs.zip','w',zipfile.ZIP_DEFLATED) as archive:
 for source,name in [(docs/'AUTOMATION-API.md','docs/AUTOMATION-API.md'),(docs/'MODULE-API.md','docs/MODULE-API.md'),(docs/'rooted-module-manifest.schema.json','docs/rooted-module-manifest.schema.json'),(UI/'automation-openapi.json','automation-openapi.json'),(WORK.parent/'examples'/'README.md','examples/README.md')]:
  add_doc(archive,source,name)
 for source in sorted((WORK.parent/'examples'/'automation').glob('*')):
  if source.is_file() and source.suffix not in {'.pyc'}:add_doc(archive,source,'examples/automation/'+source.name)
 for source in sorted((WORK.parent/'examples'/'modules').rglob('*')):
  if source.is_file() and '__pycache__' not in source.parts:add_doc(archive,source,'examples/modules/'+source.relative_to(WORK.parent/'examples'/'modules').as_posix())
with zipfile.ZipFile(UI/'rooted-design-docs.zip','w',zipfile.ZIP_DEFLATED) as archive:
 for source,name in [(docs/'ROOTED-DESIGN-API.md','ROOTED-DESIGN-API.md'),(docs/'rooted-design-theme.schema.json','rooted-design-theme.schema.json')]:add_doc(archive,source,name)
 for source in sorted((docs/'examples').iterdir()):
  if source.is_file():add_doc(archive,source,'examples/'+source.name)
shutil.copy(WORK/'vendor'/'markdown-it.min.js',UI/'markdown-it.min.js')
shutil.copy(WORK/'markdown-worker.js',UI/'markdown-worker.js')
# UI v2 Ctrl K: one index over every service page. Rows are read from the
# written HTML with the same rules palette.js applies to the live DOM (title =
# first <strong> or the label's own text, description = first <p>/<small>,
# group = nearest heading); rows built at runtime (hotkeys) come from their source.
from html.parser import HTMLParser
PALETTE_ROW=('setting-row','notify-toggle-row','notification-field','p6-settings-link','design-row','danger-row')
PALETTE_OPEN_HIDDEN=('settings-group','notify-panel')
class PaletteRows(HTMLParser):
 VOID={'area','base','br','col','embed','hr','img','input','link','meta','source','track','wbr'}
 def __init__(self,key):
  super().__init__(convert_charrefs=True);self.key=key;self.stack=[];self.items=[];self.row=None;self.head=None;self.group='';self.top='';self.skip=0
 def handle_starttag(self,tag,attrs):
  a=dict(attrs);cls=(a.get('class') or '').split()
  node={'tag':tag,'cls':cls,'id':a.get('id',''),'hidden':'hidden' in a,'cat':'data-category' in a,'skip':tag in ('script','style','select','option','textarea','button','svg') and not any(c in PALETTE_ROW for c in cls)}
  if tag in self.VOID:
   return
  self.stack.append(node)
  if self.row is None and any(c in PALETTE_ROW for c in cls):
   hidden=any(n['hidden'] and not n['cat'] and not any(c in PALETTE_OPEN_HIDDEN for c in n['cls']) for n in self.stack)
   cat=next((n['id'] for n in self.stack if 'settings-group' in n['cls']),'')
   self.row={'depth':len(self.stack),'strong':None,'own':'','desc':None,'buf':None,'hidden':hidden,'cat':cat}
  elif self.row is None and ((tag=='h2' and ('section-title' in cls or any('design-card' in n['cls'] for n in self.stack[:-1]))) or (tag=='h3' and 'notify-section-heading' in cls)):
   self.head={'depth':len(self.stack),'text':'','h2':tag=='h2'}
  elif self.row is not None:
   r=self.row
   if tag=='strong' and r['strong'] is None:r['strong']='';r['buf']=('strong',len(self.stack))
   elif tag in ('p','small') and r['desc'] is None and r['buf'] is None:r['desc']='';r['buf']=('desc',len(self.stack))
 def handle_endtag(self,tag):
  if tag in self.VOID or not self.stack:return
  while self.stack and self.stack[-1]['tag']!=tag and len(self.stack)>1:self.stack.pop()
  depth=len(self.stack)
  if self.row is not None:
   r=self.row
   if r['buf'] and r['buf'][1]==depth:r['buf']=None
   if r['depth']==depth:
    title=' '.join((r['strong'] if r['strong'] else r['own']).split())
    if title and not r['hidden']:self.items.append({'k':self.key,'c':r['cat'],'g':self.group,'s':self.top if self.top!=self.group else '','t':title,'d':' '.join((r['desc'] or '').split())})
    self.row=None
  if self.head is not None and self.head['depth']==depth:
   self.group=' '.join(self.head['text'].split())
   if self.head['h2']:self.top=self.group
   self.head=None
  self.stack.pop()
 def handle_data(self,data):
  if self.head is not None:self.head['text']+=data;return
  r=self.row
  if r is None:return
  if any(n['skip'] for n in self.stack[r['depth']:]):return
  if r['buf'] and r['buf'][0]=='strong':r['strong']+=data
  elif r['buf'] and r['buf'][0]=='desc':r['desc']+=data
  elif len(self.stack)-r['depth']<=1:r['own']+=data
def palette_rows(name,key):
 parser=PaletteRows(key);parser.feed((UI/name).read_text(encoding='utf-8'));return parser.items
palette_pages=[('settings','Настройки','Небольшие детали. Ваш характер.','rooted://settings','settings',[{'id':i,'t':label} for i,label,icon in SETTINGS_CATEGORIES]),
 ('import','Импорт данных','Закладки, история, cookies и пароли из других браузеров','rooted://import','import',[]),
 ('passwords','Пароли','Локальное хранилище паролей','rooted://passwords','key',[]),
 ('hotkeys','Горячие клавиши','Все действия браузера и их сочетания','rooted://hotkeys','keyboard',[]),
 ('design','Дизайн','Тема, цвета, фоны и анимации','rooted://design','palette',[]),
 ('providers','Подключения ИИ','Провайдеры, ключи и модели','rooted://providers','sparkle',[]),
 ('automation','Automation API','WebSocket, JSON-RPC и CDP','rooted://automation','automation',[]),
 ('modules','Модули','Локальные расширения ROOTED','rooted://modules','modules',[]),
 ('history','История','Посещённые страницы','rooted://history','history',[]),
 ('bookmarks','Закладки','Сохранённые страницы','rooted://bookmarks','bookmark',[]),
 ('downloads','Загрузки','Скачанные файлы','rooted://downloads','downloads',[]),
 ('shields','Блокировщик','Реклама, трекеры и списки фильтров','rooted://shields','shield',[])]
if (WORK/'settings-locale.html').exists():
 page=UI/'settings.html'
 text=page.read_text(encoding='utf-8')
 marker='<div class="setting-row"><label class="setting-label" for="displayName">'
 assert text.count(marker)==1
 text=text.replace(marker,(WORK/'settings-locale.html').read_text(encoding='utf-8')+marker)
 text=text.replace('</body>',script((WORK/'settings-locale.js').read_text(encoding='utf-8'))+'</body>')
 page.write_text(text,encoding='utf-8')
palette_items=[]
for name,key in [('settings.html','settings'),('import.html','import'),('password-manager.html','passwords'),('design.html','design'),('providers.html','providers'),('automation.html','automation'),('modules.html','modules'),('shields.html','shields')]:
 palette_items+=palette_rows(name,key)
# Hotkey rows are rendered by pages.js from hotkeysList; their labels live in hotkeys.cc.
_seen=set()
for label in re.findall(r'K\("[a-z0-9_]+","[a-z0-9_]+","([^"]+)"',(WORK.parent/'src'/'hotkeys.cc').read_text(encoding='utf-8')):
 if label in _seen:continue
 _seen.add(label);palette_items.append({'k':'hotkeys','c':'','g':'Действия браузера','t':label,'d':'Сочетание клавиш'})
# Shields rows are rendered by shields.js from its KEYS table.
for key,label,note in re.findall(r'\[\s*"([a-z]+)",\s*"([^"]+)",\s*"([^"]+)",?\s*\]',(WORK/'shields.js').read_text(encoding='utf-8')):
 palette_items.append({'k':'shields','c':'','g':'По умолчанию — для всех сайтов','t':label,'d':note})
# Pages without setting rows: their main actions, found on arrival by visible text.
for key,group,title,note in [('import','Импорт','Что импортировать','Закладки, история, cookies и пароли — для всех отмеченных профилей'),('import','Импорт','Откуда импортировать','Установленные браузеры и их профили'),('import','Импорт','HTML-закладки','Файл закладок из любого браузера'),('import','Защищённые данные: cookies v20 и пароли','Файл cookies','Зашифрованный перенос через расширение ROOTED'),('import','Защищённые данные: cookies v20 и пароли','CSV паролей','Экспорт из менеджера паролей исходного браузера'),
 ('providers','Подключения','Добавить провайдера','Base URL, формат API, ключ и модели'),('providers','Подключения','Запасная модель','Используется, когда основная модель не отвечает'),('providers','Подключение','Base URL','Адрес OpenAI-совместимого или своего API'),('providers','Подключение','Формат API',''),('providers','Подключение','API-ключ','Хранится под защитой Windows DPAPI'),('providers','Модели','Модели','Автопрофиль и ручные настройки моделей'),
 ('modules','Модули','Пересканировать','Найти новые модули в папке профиля'),('modules','Модули','Открыть папку','Папка модулей в профиле ROOTED'),('modules','Последние события','Последние события','modules.log · 200 строк'),
 ('downloads','Загрузки','Поиск по загрузкам','Имя файла или адрес'),('history','История','Поиск по истории','По названию, адресу, дню и часу'),('bookmarks','Закладки','Поиск по закладкам','По названию и адресу')]:
 palette_items.append({'k':key,'c':'','g':group,'t':title,'d':note,'x':1})
assert len(palette_items)>120,'palette index looks empty: '+str(len(palette_items))
messages=catalogs(WORK/'locales')
# Only rows extracted from our build templates. Never look up user or live DOM text.
palette_labels={ru:messages['en-US'][key] for key,ru in messages['ru-RU'].items()
                if isinstance(ru,str) and isinstance(messages['en-US'][key],str)}
def palette_entry(row):
 item={k:v for k,v in row.items() if v or k=='sub'}
 en={k:palette_labels[v] for k,v in item.items() if k in ('t','g','d') and
     v in palette_labels and v!=palette_labels[v]}
 if en:item['en']=en
 return item
palette_index={
 'pages':[palette_entry(dict(k=k,t=t,d=d,u=u,i=i,sub=[palette_entry(x) for x in sub]))
          for k,t,d,u,i,sub in palette_pages],
 'items':[palette_entry(x) for x in palette_items]}
palette_json=json.dumps(palette_index,ensure_ascii=False,separators=(',',':')).replace('</','<\\/')
for page in UI.glob('*.html'):
 text=page.read_text(encoding='utf-8')
 if '/*ROOTED_PALETTE_INDEX*/null' in text:page.write_text(text.replace('/*ROOTED_PALETTE_INDEX*/null',palette_json),encoding='utf-8')
print('Palette index:',len(palette_items),'rows over',len(palette_pages),'pages')
# First-run UI is embedded like other trusted resources: no new script URLs.
if (WORK/'welcome.html').exists():
 welcome=(WORK/'welcome.html').read_text(encoding='utf-8')
 assert welcome.count('<!--ROOTED_HEAD-->')==1 and welcome.count('<!--ROOTED_WELCOME-->')==1
 welcome=welcome.replace('<!--ROOTED_HEAD-->','<style>'+css+'\n'+(WORK/'welcome.css').read_text(encoding='utf-8')+'</style>'+script(common))
 welcome=welcome.replace('<!--ROOTED_WELCOME-->',script((WORK/'welcome.js').read_text(encoding='utf-8')))
 (UI/'welcome.html').write_text(welcome,encoding='utf-8')
runtime=(WORK/'i18n.js').read_text(encoding='utf-8')
for page in sorted(UI.glob('*.html')):
 text=page.read_text(encoding='utf-8')
 page.write_text(compile_page(page.stem,text,messages,runtime),encoding='utf-8')
# Self-contained and explicitly isolated preview; no fake cefQuery in the production files.
embedded={p.name:p.read_text(encoding='utf-8') for p in sorted(UI.glob('*.html'))}
embedded['index.html']=embedded['index.html'].replace('<link rel="stylesheet" href="app.css">','<style>'+(UI/'app.css').read_text(encoding='utf-8')+'</style>').replace('<script src="app.js"></script>',script((UI/'app.js').read_text(encoding='utf-8')))
for asset in ['omnibox-core.js','omnibox.js']:
 embedded['index.html']=embedded['index.html'].replace('<script src="'+asset+'"></script>',script((UI/asset).read_text(encoding='utf-8')))
for name in ['omnibox-popup.html','ai.html','downloads-popup.html','shields-popup.html','providers.html','newtab.html','design.html','downloads.html']:
 for asset in ['app.css','ai.css','providers.css','omnibox.css']:
  inline='<style>'+(UI/asset).read_text(encoding='utf-8')+'</style>'
  embedded[name]=embedded[name].replace('<link rel="stylesheet" href="'+asset+'">',inline).replace('<link rel="stylesheet" href="rooted://app/'+asset+'">',inline)
 for asset in ['omnibox-popup.js','common.js','markdown-it.min.js','model-catalog.js','model-picker.js','chat-view.js','drilldown.js','lightbox.js','api-contract.generated.js','ai-core.js','ai-runtime.js','agent-runtime.js','ai-state.js','ai-compose.js','ai.js','ai-views.js','providers.js','greeting.js','design-page.js','downloads.js']:
  inline=script((UI/asset).read_text(encoding='utf-8'))
  embedded[name]=embedded[name].replace('<script src="'+asset+'"></script>',inline).replace('<script src="rooted://app/'+asset+'"></script>',inline)
logo='data:image/png;base64,'+base64.b64encode((UI/'logo-strip.png').read_bytes()).decode()
preview_css='''html,body{height:100%;overflow:hidden}body{display:flex;flex-direction:column}.preview-bar{height:48px;flex:none;display:flex;align-items:center;gap:16px;padding:0 24px;border-bottom:1px solid var(--line);background:var(--surface);font-size:14px;color:var(--muted)}.preview-label{color:var(--accent);margin-right:auto}.preview-label:before{content:'•';margin-right:8px}.preview-bar button{height:44px;padding:0 8px;background:transparent;color:var(--muted);font-size:14px}.preview-bar button:hover{color:var(--text)}iframe{display:block;border:0;width:100%}#chromeFrame{height:90px;flex:0 0 90px}#contentFrame{flex:1;min-height:0}#previewModal{padding:0;overflow:hidden;border:0;border-radius:12px;margin:auto;max-width:calc(100vw - 24px);max-height:calc(100vh - 24px);background:var(--dialog)}#previewModal::backdrop{background:#060b0866;backdrop-filter:blur(3px)}#previewModal.menu{margin:60px 20px 0 auto}#popupFrame{height:100%}#previewNote{position:fixed;left:50%;bottom:24px;transform:translateX(-50%);max-width:calc(100% - 32px);border:1px solid var(--control-line);border-radius:10px;background:var(--dialog);padding:12px 16px;font-size:14px;color:var(--text);z-index:20}@media(max-width:700px){.preview-bar{padding:0 12px;gap:8px}.preview-long,#demoSession{display:none}#previewModal.menu{margin-right:12px}.preview-bar button{padding:0 4px}}'''
preview_css+='''#preview-workspace{display:flex;flex:1;min-height:0}#contentFrame{height:100%;min-width:0}#aiFrame{flex:0 0 410px;width:410px;height:100%;border-left:1px solid var(--line)}#aiFrame[hidden]{display:none}#preview-workspace{position:relative}#aiFrame[data-layout=overlay]{position:absolute;inset:0;width:100%!important;border:0;z-index:2}#aiFrame[data-layout=paper],#aiFrame[data-layout=graphite],#aiFrame[data-layout=neon],#aiFrame[data-layout=editorial]{position:absolute;right:16px;bottom:16px;width:400px!important;height:min(640px,calc(100% - 32px));border:0;border-radius:22px;z-index:2;box-shadow:0 30px 80px -20px rgb(0 0 0/.55)}#aiFrame[data-layout=neon]{width:390px!important;height:min(720px,calc(100% - 32px));border-radius:36px}#aiFrame[data-layout=editorial]{width:380px!important;height:min(680px,calc(100% - 32px));border-radius:30px}@media(max-width:700px){#aiFrame{flex:0 0 100%;width:100%}#preview-workspace:has(#aiFrame:not([hidden])) #contentFrame{display:none}}'''
preview_css+='''#previewModal.downloads-popup{margin:114px 8px 0 auto}#previewModal.downloads-popup::backdrop{background:transparent;backdrop-filter:none}'''
preview_css+='''#previewModal.session{margin:138px 0 0 0;max-width:100vw;border-radius:0}#previewModal.session::backdrop{background:transparent;backdrop-filter:none}#previewModal.shields-popup{margin:114px 72px 0 auto}#previewModal.shields-popup::backdrop{background:transparent;backdrop-filter:none}'''
phase6_catalog=json.loads((WORK.parent/'api'/'rooted-api.catalog.json').read_text(encoding='utf-8'))
payload='const ROOTED_LOGO='+json.dumps(logo)+';const ROOTED_PAGES='+json.dumps(embedded,ensure_ascii=False).replace('</script','<\\/script')+';const ROOTED_PHASE6_CATALOG='+json.dumps(phase6_catalog,ensure_ascii=False,separators=(',',':')).replace('</script','<\\/script')+';\n'+(WORK/'preview.js').read_text(encoding='utf-8')
preview='<!doctype html><html lang="ru" data-theme="dark" data-accent="mint"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>Rooted · Предпросмотр интерфейса</title><style>'+css+preview_css+'</style></head><body><header class="preview-bar"><span class="preview-label">Предпросмотр<span class="preview-long"> · примеры данных, не ваш браузер</span></span><button id="demoMenu">Меню</button><button id="demoSession">Восстановление сессии</button><button id="demoReset">Сбросить</button></header><iframe id="chromeFrame" title="Панель браузера"></iframe><div id="preview-workspace"><iframe id="contentFrame" title="Содержимое вкладки"></iframe><iframe id="aiFrame" title="ИИ-помощник"></iframe></div><dialog id="previewModal"><iframe id="popupFrame" title="Диалог браузера"></iframe></dialog><div id="previewNote" role="status" hidden></div>'+script(payload)+'</body></html>'
(OUT/'preview.html').write_text(compile_page('preview',preview,messages,runtime),encoding='utf-8')
# One generator owns all API outputs, including MSVC-safe string chunks.
(OUT/'src').mkdir(exist_ok=True)
for name in ['browser_help.generated.h','api_contract.generated.h','automation_catalog.generated.h']:
 source=WORK.parent/'src'/name
 if source.resolve() != (OUT/'src'/name).resolve():shutil.copyfile(source,OUT/'src'/name)
if (WORK.parent/'api'/'rooted-api.catalog.json').resolve() != (UI/'rooted-api.catalog.json').resolve():
 shutil.copyfile(WORK.parent/'api'/'rooted-api.catalog.json',UI/'rooted-api.catalog.json')
# Every shipped UI resource and every local HTML dependency must be accepted by
# UiSchemeFactory. This catches missing popup/pages before a Windows build.
scheme=(WORK.parent/'src'/'scheme.cc').read_text(encoding='utf-8')
match=re.search(r'static const std::set<std::string> files=\{(.*?)\};',scheme,re.S)
assert match,'scheme.cc whitelist not found'
allowed=set(re.findall(r'"(/[^"]+)"',match.group(1)))
missing=['/'+p.name for p in UI.iterdir() if p.is_file() and '/'+p.name not in allowed]
for page in UI.glob('*.html'):
 for ref in re.findall(r'(?:src|href)="([^"]+)"',page.read_text(encoding='utf-8')):
  if ref.startswith(('data:','blob:','#','http://','https://')):continue
  # rooted://settings/history/design/... are navigable scheme routes, not files.
  if ref.startswith('rooted://') and not ref.startswith('rooted://app/'):continue
  path='/'+(ref.split('rooted://app/',1)[1] if ref.startswith('rooted://app/') else ref.lstrip('/'))
  if path not in allowed:missing.append(page.name+' -> '+path)
assert not missing,'rooted:// whitelist missing: '+', '.join(sorted(set(missing)))
print('Built',len(list(UI.iterdir())),'drop-in resources and preview.html; whitelist OK')

dom=re.split(r'\nif\s*\(\s*typeof\s+module\b', (WORK/'dom-tools.js').read_text(encoding='utf-8'), maxsplit=1)[0]
assert 'module.exports' not in dom, 'CommonJS export must not enter the CDP function expression'
# strip comments preceding the function for a valid function expression
fn=dom[dom.index('async function rootedDOM'):].strip()
(OUT/'src').mkdir(exist_ok=True)
assert ')ROOTEDJS"' not in fn, 'Raw string delimiter occurs in DOM tools'
segments=['#pragma once\ninline constexpr const char* kRootedDOM =\n']
for i in range(0,len(fn),2048):segments.append('R"ROOTEDJS('+fn[i:i+2048]+')ROOTEDJS"\n')
segments.append(';\n')
(OUT/'src'/'dom_tools.generated.h').write_text(''.join(segments),encoding='utf-8')
