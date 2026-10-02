from pathlib import Path
r=Path(__file__).resolve().parents[1]
def text(f):return (r/f).read_text(errors="ignore")
c=text("src/rooted_main.cc");d=text("ui-source/design-page.js");h=text("ui-source/design.html");b=text("ui-source/build.py");p=text("ui-source/pages.js");a=text("ui-source/design-api.js");css=text("ui-source/common.css")+text("ui-source/phase6.css")
checks={
"no taskbar corner badge":'SetOverlayIcon(hwnd,nullptr' in c and 'SetOverlayIcon(hwnd,icon' not in c,
"actual rounded dynamic icon":all(x in c for x in ['WM_SETICON','SetClassLongPtrW','RootedIconShapeCoverage']),
"time mode live refresh":all(x in c for x in ['SetTimer(hwnd,0x524C,60000','case WM_TIMER','st.wHour>=16']),
"surface gradient editor":all(x in h+d for x in ['surfaceGradientStart','surfaceGradientEnd','surfaceGradientAngle']),
"surface transparency":'surfaceBackgroundOpacity' in h+d and 'opacity: clamp(bg.opacity' in a,
"honest page preview":'surfaceBackgroundPreview' in h+d and all(x in d for x in ['const preview=$("surfaceBackgroundPreview")','previewStyle(preview,effective)','preview.style.aspectRatio=ratios[surfaceBackgroundScope]','preview.dataset.previewLabel']),
"custom appearance state":all(x in p+b for x in ['customAccentIndicator','Кастомная Design-тема','customAppearanceNote']),
"rounded dialogs":'body[data-page="confirm"]' in css and 'body[data-page="session"]' in css,
"copy corrections":all(x in b for x in ['Небольшие детали. Ваш характер.','Настройка хоткеев для действий','Выберите данные для переноса','<i>→</i>'])}
for k,v in checks.items():print(("PASS" if v else "FAIL")+": "+k)
raise SystemExit(not all(checks.values()))
