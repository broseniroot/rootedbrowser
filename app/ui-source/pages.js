(() => {
  "use strict";
  const R = window.RootedUI,
    $ = (id) => document.getElementById(id),
    page = document.body.dataset.page;
  function action(icon, title, fn, extra = "") {
    const b = document.createElement("button");
    b.type = "button";
    b.className = "icon-button " + extra;
    b.title = title;
    b.setAttribute("aria-label", title);
    b.innerHTML = R.icon(icon);
    b.onclick = async () => {
      if (b.disabled) return;
      b.disabled = true;
      try {
        await fn();
      } catch (e) {
        R.toast(e.message);
      } finally {
        if (b.isConnected) b.disabled = false;
      }
    };
    return b;
  }
  if (page === "data") {
    const section =
      window.__ROOTED_PREVIEW_TAB__ ||
      new URLSearchParams(location.search).get("tab") ||
      (location.hostname === "bookmarks" ? "bookmarks" : "history");
    if (section === "settings") {
      R.go("settings");
      return;
    }
    const history = section !== "bookmarks";
    function setDataLabels() {
      const title = history ? (globalThis.RootedI18n?.t('common.history') ?? "История") : (globalThis.RootedI18n?.t('common.bookmarks') ?? "Закладки");
      document.title = title + " — Rooted";
      $("pageTitle").textContent = title;
      $("pageSubtitle").textContent = history
        ? (globalThis.RootedI18n?.t('data.returnToPagesYouVeVisited') ?? "Вернуться к тому, что было важным.")
        : (globalThis.RootedI18n?.t('data.yourFavoritePagesInOnePlace') ?? "Ваше важное — в одном месте.");
      $("q").placeholder = history ? (globalThis.RootedI18n?.t('data.searchHistory') ?? "Поиск по истории") : (globalThis.RootedI18n?.t('data.searchBookmarks') ?? "Поиск по закладкам");
      $("q").setAttribute("aria-label", $("q").placeholder);
    }
    R.sectionActive(history ? "history" : "bookmarks");
    setDataLabels();
    addEventListener("rooted-locale", () => {
      setDataLabels();
      // Render the same filters with localized counts, dates and action buttons.
      clearTimeout(timer);
      refresh();
    });
    $("clearbtn").hidden = !history;
    // r8952-history-filter-start: чистая проверка даты/часа визита.
    // dateStr "YYYY-MM-DD" — тот же календарный день (локальное время);
    // timeStr "HH:MM" — тот же час. Пустые строки — без фильтра.
    // Тестируется в history_filter_offline.mjs, DOM не нужен.
    const rootedHistoryMatch = (atSec, dateStr, timeStr) => {
      if (!dateStr && !timeStr) return true;
      const d = new Date(Number(atSec) * 1000);
      if (Number.isNaN(d.getTime())) return false;
      if (dateStr) {
        const parts = String(dateStr).split("-").map(Number);
        if (parts.length !== 3 || parts.some((n) => !Number.isFinite(n))) return false;
        if (d.getFullYear() !== parts[0] || d.getMonth() + 1 !== parts[1] || d.getDate() !== parts[2]) return false;
      }
      if (timeStr) {
        const h = Number(String(timeStr).split(":")[0]);
        if (!Number.isFinite(h) || d.getHours() !== h) return false;
      }
      return true;
    };
    // r8952-history-filter-end
    const dateRow = $("dateFilterRow"), fdate = $("fdate"), ftime = $("ftime"), fclear = $("fdateClear");
    const dateActive = () => history && dateRow && ((fdate && fdate.value) || (ftime && ftime.value));
    if (dateRow) dateRow.hidden = !history;
    let sequence = 0,
      timer,
      clearing = false,
      pageSize = 200;
    async function refresh() {
      const request = ++sequence,
        term = $("q").value;
      const list = $("list");
      list.setAttribute("aria-busy", "true");
      try {
        const [data, marked] = await Promise.all([
          R.json({ cmd: history ? "historyList" : "bookmarksList", q: term }),
          history ? R.json({ cmd: "bookmarksList", q: "" }) : Promise.resolve(null),
        ]);
        if (request !== sequence) return;
        let items = data[history ? "v" : "b"];
        if (!Array.isArray(items)) throw new Error((globalThis.RootedI18n?.t('data.theBrowserReturnedAnInvalidList') ?? "Браузер вернул некорректный список."));
        items = items.filter((x) => x && typeof x.u === "string");
        if (history) {
          items.sort((a, b) => Number(b.at || 0) - Number(a.at || 0));
          const ds = fdate ? fdate.value : "", ts = ftime ? ftime.value : "";
          if (ds || ts) items = items.filter((x) => rootedHistoryMatch(x.at, ds, ts));
          if (fclear) fclear.hidden = !(ds || ts);
        }
        const stars = new Set((marked?.b || []).map((x) => x.u));
        list.className = history ? "history-list" : "bookmark-grid";
        list.replaceChildren();
        const totalItems = items.length;
        const renderItems = items.slice(0, pageSize);
        $("listCount").textContent = (globalThis.RootedI18n?.t('data.showing') ?? "Показано: ") + renderItems.length + (totalItems > renderItems.length ? (globalThis.RootedI18n?.t('data.of') ?? " из ") + totalItems : "");
        if (!items.length) {
          list.className = "";
          const dated = history && !term && dateActive();
          R.empty(
            list,
            term ? (globalThis.RootedI18n?.t('data.noResults') ?? "Ничего не найдено") : dated ? (globalThis.RootedI18n?.t('data.noVisitsInThisPeriod') ?? "За этот период ничего нет") : history ? (globalThis.RootedI18n?.t('data.yourHistoryIsEmpty') ?? "История пока пуста") : (globalThis.RootedI18n?.t('data.noBookmarksYet') ?? "Закладок пока нет"),
            term
              ? (globalThis.RootedI18n?.t('data.tryAnotherSearch') ?? "Попробуйте другой запрос.")
              : dated
                ? (globalThis.RootedI18n?.t('data.chooseADifferentDayOrHourOr') ?? "Измените день или час либо сбросьте фильтр крестиком.")
                : history
                  ? (globalThis.RootedI18n?.t('data.sitesYouVisitWillAppearHere') ?? "Посещённые сайты появятся здесь.")
                  : (globalThis.RootedI18n?.t('data.useTheStarInTheAddressBar') ?? "Сохраните страницу с помощью звезды в адресной строке."),
            history ? "history" : "bookmark",
          );
          return;
        }
        let previousDay = "";
        for (const it of renderItems) {
          if (history) {
            const day = R.day(it.at);
            if (day !== previousDay) {
              const h = document.createElement("div");
              h.className = "day";
              h.textContent = day;
              list.appendChild(h);
              previousDay = day;
            }
          }
          const row = document.createElement("div");
          row.className = history ? "history-item" : "bookmark-card";
          if (history) {
            const time = document.createElement("time");
            time.className = "history-time";
            time.textContent = R.time(it.at);
            row.appendChild(time);
          }
          const link = document.createElement("a");
          link.className = "row-link";
          link.href = /^(https?:\/\/|rooted:\/\/|file:\/\/|about:)/i.test(it.u) ? it.u : "#";
          link.title = (it.t || it.u) + "\n" + it.u + (history ? "\n" + R.stamp(it.at) : "");
          link.onclick = (e) => {
            e.preventDefault();
            R.open(it.u);
          };
          const copy = document.createElement("span");
          copy.className = "row-copy";
          const name = document.createElement("span"),
            sub = document.createElement("span"),
            host = document.createElement("span");
          name.className = "row-title";
          name.textContent = it.t || it.u;
          sub.className = "row-subtitle";
          host.className = "host-label";
          host.textContent = R.hostOf(it.u);
          sub.appendChild(host);
          if (history) {
            const time = document.createElement("span");
            time.className = "mobile-time";
            time.textContent = R.time(it.at);
            sub.appendChild(time);
          }
          copy.append(name, sub);
          link.append(R.favicon(it.f, R.hostOf(it.u)), copy);
          const actions = document.createElement("div");
          actions.className = "row-actions";
          if (history) {
            const star = action(
              "star",
              stars.has(it.u) ? (globalThis.RootedI18n?.t('data.removeBookmark') ?? "Убрать из закладок") : (globalThis.RootedI18n?.t('data.addBookmark') ?? "Добавить в закладки"),
              async () => {
                await R.query({ cmd: "bookmarkToggle", url: it.u, title: it.t || "" });
                await refresh();
              },
              stars.has(it.u) ? "on" : "",
            );
            star.setAttribute("aria-pressed", String(stars.has(it.u)));
            actions.appendChild(star);
          }
          actions.appendChild(
            action(
              "trash",
              history ? (globalThis.RootedI18n?.t('data.removeFromHistory') ?? "Удалить из истории") : (globalThis.RootedI18n?.t('data.deleteBookmark') ?? "Удалить закладку"),
              async () => {
                if (
                  history &&
                  !(await R.confirm({
                    title: (globalThis.RootedI18n?.t('data.removeFromHistoryLabel') ?? "Удалить из истории?"),
                    text:
                      (globalThis.RootedI18n?.t('data.allVisitsToThisPageWillBe') ?? "Записи об этой странице будут удалены из истории. ") +
                      (it.t || R.hostOf(it.u)),
                    accept: (globalThis.RootedI18n?.t('common.delete') ?? "Удалить"),
                  }))
                )
                  return;
                await R.query(
                  history
                    ? { cmd: "historyRemove", url: it.u }
                    : { cmd: "bookmarkToggle", url: it.u, title: it.t || "" },
                );
                await refresh();
              },
              "danger",
            ),
          );
          row.append(link, actions);
          list.appendChild(row);
        }
        if (totalItems > renderItems.length) {
          const more=document.createElement("button");more.type="button";more.className="button history-more";more.textContent=(globalThis.RootedI18n?.t('data.showMore') ?? "Показать ещё");more.onclick=()=>{pageSize+=200;refresh();};list.appendChild(more);
        }
      } catch (e) {
        if (request !== sequence) return;
        list.className = "";
        $("listCount").textContent = "";
        R.empty(list, (globalThis.RootedI18n?.t('data.couldnTLoadData') ?? "Не удалось загрузить данные"), e.message, "warning", refresh);
      } finally {
        if (request === sequence) list.setAttribute("aria-busy", "false");
      }
    }
    $("q").addEventListener("input", () => {
      clearTimeout(timer);
      pageSize=200;timer = setTimeout(refresh, 220);
    });
    // Фильтр по дню и часу (только история; у закладок нет меток времени).
    for (const el of [fdate, ftime]) {
      el?.addEventListener("input", () => {
        clearTimeout(timer);
        pageSize = 200;
        timer = setTimeout(refresh, 220);
      });
    }
    if (fclear) {
      fclear.onclick = () => {
        if (fdate) fdate.value = "";
        if (ftime) ftime.value = "";
        fclear.hidden = true;
        pageSize = 200;
        refresh();
      };
    }
    $("clearbtn").onclick = async () => {
      if (clearing) return;
      clearing = true;
      try {
        if (
          !(await R.confirm({
            title: (globalThis.RootedI18n?.t('data.clearBrowsingHistory') ?? "Очистить историю?"),
            text: (globalThis.RootedI18n?.t('data.thisWillPermanentlyRemoveAllRecordsOf') ?? "Все записи о посещённых сайтах будут удалены. Это действие нельзя отменить."),
            accept: (globalThis.RootedI18n?.t('data.clear') ?? "Очистить"),
          }))
        )
          return;
        await R.query({ cmd: "historyClear" });
        await refresh();
        R.toast((globalThis.RootedI18n?.t('data.browsingHistoryCleared') ?? "История очищена."));
      } catch (e) {
        R.toast(e.message);
      } finally {
        clearing = false;
      }
    };
    refresh();
  }
  if (page === "settings") {
    R.sectionActive("settings");
    const search = $("search"), errorPages=$("errorPages"),
      bar = $("showBar");
    let model = { search: "ddg", showBar: "1" };
    const suggestions=$("searchSuggestions");
    suggestions.onchange=async()=>{suggestions.disabled=true;try{await R.query({cmd:'setSetting',k:'searchSuggestions',v:suggestions.value});}catch(e){R.toast(e.message);await load();}finally{suggestions.disabled=false;}};
    search.disabled = bar.disabled = true;
    const audioViz=$("audioVisualizer");
    if(audioViz){
      const vizStyle=$("audioVizStyle"),vizScope=$("audioVizScope"),vizOrder=$("audioVizOrder"),vizFade=$("audioVizFade"),vizStrength=$("audioVizFadeStrength"),vizStrengthOut=$("audioVizFadeStrengthValue"),vizReset=$("audioVizReset"),vizRound=$("audioVizRound"),vizRoundRow=$("audioVizRoundRow"),vizVolume=$("audioVizVolume");
      // Defaults: the same values storage.cc reports for an unset key.
      const VIZ_DEFAULTS=[["audioVisualizer","1"],["audioVizStyle","bars"],["audioVizScope","browser"],["audioVizOrder","inner"],["audioVizFade","out"],["audioVizFadeStrength","70"],["audioVizRound",""],["audioVizVolume","1"]];
      // «Скругление» only for «Полоски» / «Столбики».
      const vizRoundShow=()=>{if(!vizRoundRow||!vizStyle)return;const show=["bars","columns"].includes(vizStyle.value);vizRoundRow.hidden=!show;vizRoundRow.style.display=show?"":"none";};
      const vizSync=(on)=>{for(const el of [vizStyle,vizScope,vizOrder,vizFade,vizStrength,vizRound,vizVolume])if(el)el.disabled=!on;};
      const vizApply=(s)=>{const on=s.audioVisualizer!=="0";audioViz.setAttribute("aria-checked",String(on));if(vizStyle){let extra=[];try{extra=JSON.parse(localStorage.getItem("rooted.audioViz.styles")||"[]");}catch{}const want=s.audioVizStyle||"bars";for(const st of Array.isArray(extra)?extra:[]){if(!st||!/^[a-z0-9][a-z0-9_-]{0,31}$/.test(st.id)||[...vizStyle.options].some(o=>o.value===st.id))continue;const o=document.createElement("option");o.value=st.id;o.textContent=String(st.label||st.id).slice(0,48);vizStyle.append(o);}if(![...vizStyle.options].some(o=>o.value===want)){const o=document.createElement("option");o.value=want;o.textContent=want+(globalThis.RootedI18n?.t('settings.moduleNotLoaded') ?? " (модуль не загружен)");vizStyle.append(o);}vizStyle.value=want;}if(vizScope)vizScope.value=s.audioVizScope||"browser";if(vizOrder)vizOrder.value=s.audioVizOrder||"inner";if(vizFade)vizFade.value=s.audioVizFade||"out";if(vizStrength){const n=Number(s.audioVizFadeStrength);vizStrength.value=String(Number.isFinite(n)&&s.audioVizFadeStrength!==""&&s.audioVizFadeStrength!=null?Math.max(0,Math.min(100,n)):70);if(vizStrengthOut)vizStrengthOut.textContent=vizStrength.value+"%";}if(vizRound)vizRound.value=["none","top","both"].includes(s.audioVizRound)?s.audioVizRound:"none";if(vizVolume)vizVolume.setAttribute("aria-checked",String(s.audioVizVolume!=="0"));vizRoundShow();vizSync(on);};
      R.json({cmd:"settingsData"}).then(vizApply).catch(()=>{});
      for(const [el,key] of [[vizStyle,"audioVizStyle"],[vizScope,"audioVizScope"],[vizOrder,"audioVizOrder"],[vizFade,"audioVizFade"],[vizStrength,"audioVizFadeStrength"],[vizRound,"audioVizRound"]])if(el)el.onchange=async()=>{if(el===vizStyle)vizRoundShow();try{await R.query({cmd:"setSetting",k:key,v:el.value});}catch(e){R.toast(e.message);}};
      if(vizStrength)vizStrength.oninput=()=>{if(vizStrengthOut)vizStrengthOut.textContent=vizStrength.value+"%";};
      audioViz.onclick=async()=>{if(audioViz.disabled)return;audioViz.disabled=true;const next=audioViz.getAttribute("aria-checked")==="true"?"0":"1";try{await R.query({cmd:"setSetting",k:"audioVisualizer",v:next});audioViz.setAttribute("aria-checked",String(next==="1"));vizSync(next==="1");}catch(e){R.toast(e.message);}finally{audioViz.disabled=false;}};
      // 8.9.10.9 · owner notes 2026-10-08 #10: «Учитывать громкость» (audioVizVolume, default on).
      if(vizVolume)vizVolume.onclick=async()=>{if(vizVolume.disabled)return;vizVolume.disabled=true;const next=vizVolume.getAttribute("aria-checked")==="true"?"0":"1";try{await R.query({cmd:"setSetting",k:"audioVizVolume",v:next});vizVolume.setAttribute("aria-checked",String(next==="1"));}catch(e){R.toast(e.message);}finally{vizVolume.disabled=audioViz.getAttribute("aria-checked")!=="true";}};
      if(vizReset)vizReset.onclick=async()=>{if(vizReset.disabled)return;vizReset.disabled=true;try{for(const [k,v] of VIZ_DEFAULTS)await R.query({cmd:"setSetting",k,v});vizApply(Object.fromEntries(VIZ_DEFAULTS));R.toast((globalThis.RootedI18n?.t('settings.visualizerReset') ?? "Визуализация сброшена"));}catch(e){R.toast(e.message);}finally{vizReset.disabled=false;}};
    }
    const lastTabClose=$("lastTabClose");
    if(lastTabClose){
      R.json({cmd:"settingsData"}).then(s=>{lastTabClose.value=["confirm","close","keep"].includes(s.lastTabClose)?s.lastTabClose:"confirm";}).catch(()=>{});
      lastTabClose.onchange=async()=>{try{await R.query({cmd:"setSetting",k:"lastTabClose",v:lastTabClose.value});}catch(e){R.toast(e.message);}};
    }
    function renderAppearance() {
      const pref = R.getAppearance(), design = window.RootedDesign?.get?.(), custom = !!design && Object.keys(design.tokens || {}).length > 0;
      $("theme").value = custom ? "custom" : pref.theme; $("theme").disabled = custom; $("customAppearanceNote").hidden = !custom;
      let customAccent=$("customAccentIndicator");if(custom&&!customAccent){customAccent=document.createElement("button");customAccent.id="customAccentIndicator";customAccent.type="button";customAccent.className="accent-option";customAccent.disabled=true;customAccent.innerHTML='<span class="accent-dot">'+R.icon("check")+'</span>';document.querySelector(".accent-options").append(customAccent)}
      document.querySelectorAll("[data-accent-choice]").forEach((b) => {b.hidden=custom;b.disabled=custom;b.setAttribute("aria-pressed", String(!custom && b.dataset.accentChoice === pref.accent));});
      if(customAccent){customAccent.hidden=!custom;customAccent.setAttribute("aria-pressed",String(custom));customAccent.title=`${(globalThis.RootedI18n?.t('settings.accentLabel') ?? "Кастомный акцент: ")}${design.tokens.accent||(globalThis.RootedI18n?.t('settings.inherited') ?? "наследуется")}`;customAccent.querySelector(".accent-dot").style.setProperty("--swatch",design.tokens.accent||"var(--accent)")}
    }
    renderAppearance();
    addEventListener("rooted-appearance", renderAppearance); window.RootedDesign?.subscribe?.(renderAppearance);
    $("theme").onchange = () => R.setAppearance({ theme: $("theme").value });
    document
      .querySelectorAll("[data-accent-choice]")
      .forEach((b) => (b.onclick = () => R.setAppearance({ accent: b.dataset.accentChoice })));
    $("resetAppearance").onclick = () => {
      R.setAppearance({ theme: "dark", accent: "mint" });
      R.toast((globalThis.RootedI18n?.t('settings.appearanceReset') ?? "Оформление сброшено."));
    };
    async function load() {
      try {
        const s = await R.json({ cmd: "settingsData" });
        model = {
          search: ["ddg", "google", "bing", "brave"].includes(s.search) ? s.search : "ddg",
          showBar: [false, 0, "0"].includes(s.showBar) ? "0" : "1",
        };
        aiSettingsApply(s);
        $("displayName").value=s.displayName||"";if($("uiScale"))$("uiScale").value=["80","90","100","110","125","150","175","200"].includes(s.uiScale)?(s.uiScale==="100"?"auto":s.uiScale):"auto";$("motion").value=["genie","fade","slide","none"].includes(s.motion)?s.motion:"genie";errorPages.value=s.errorPages||"custom";
        search.value = model.search;
        // Live completions are the default; only an explicit "0" means local-only.
        suggestions.value=s.searchSuggestions==='0'?'0':'1';
        bar.setAttribute("aria-checked", String(model.showBar === "1"));
        search.disabled = bar.disabled = false;
        R.status($("settingsStatus"), "");
      } catch (e) {
        search.disabled = bar.disabled = true;
        R.status($("settingsStatus"), e.message, load);
      }
    }
    // AI-CHAT-STYLES-PLAN: «Вид ИИ-чата», smooth output, follow-ups, quick actions, voice.
    function aiSettingsApply(s){
      if($("aiChatStyle"))$("aiChatStyle").value=["base","glass","cosmos","paper","graphite","studio","neon","editorial"].includes(s.aiChatStyle)?s.aiChatStyle:"base";
      for(const [id,on] of [["aiSmoothText",s.aiSmoothText!=="0"],["aiFollowups",s.aiFollowups!=="0"],["aiVoiceReview",s.aiVoiceReview==="1"]])if($(id))$(id).setAttribute("aria-checked",String(on));
      const quick=String(s.aiQuickActions||"summary,translate,find,compare");const picked=quick==="none"?[]:quick.split(",");
      document.querySelectorAll("#aiQuickActions [data-quick]").forEach(c=>{c.checked=picked.includes(c.dataset.quick);});
      if($("aiVoiceModel"))$("aiVoiceModel").value=s.aiVoiceModel==="base"?"base":"small";
      if($("aiVoiceLang"))$("aiVoiceLang").value=["ru","en"].includes(s.aiVoiceLang)?s.aiVoiceLang:"auto";
      voiceStatus();
    }
    const aiSet=async(k,v,label)=>{try{await R.query({cmd:"setSetting",k,v});await R.refreshPreferences?.();if(label)R.toast(label);}catch(e){R.toast(e.message);}};
    if($("aiChatStyle"))$("aiChatStyle").onchange=()=>{const o=$("aiChatStyle").selectedOptions[0];aiSet("aiChatStyle",$("aiChatStyle").value,(globalThis.RootedI18n?.t('settings.aiChatStyle') ?? "Вид ИИ-чата: ")+(o?o.textContent:""));};
    for(const id of ["aiSmoothText","aiFollowups","aiVoiceReview"]){const sw=$(id);if(!sw)continue;sw.onclick=async()=>{if(sw.disabled)return;sw.disabled=true;const next=sw.getAttribute("aria-checked")==="true"?"0":"1";try{await R.query({cmd:"setSetting",k:id,v:next});sw.setAttribute("aria-checked",String(next==="1"));await R.refreshPreferences?.();}catch(e){R.toast(e.message);}finally{sw.disabled=false;}};}
    document.querySelectorAll("#aiQuickActions [data-quick]").forEach(c=>c.addEventListener("change",()=>{const v=[...document.querySelectorAll("#aiQuickActions [data-quick]")].filter(x=>x.checked).map(x=>x.dataset.quick);aiSet("aiQuickActions",v.length?v.join(","):"none");}));
    if($("aiVoiceLang"))$("aiVoiceLang").onchange=()=>aiSet("aiVoiceLang",$("aiVoiceLang").value);
    // §5.13 voice model: download on request into <профиль>\stt, progress is polled.
    let voiceTimer=0;
    const mb=n=>Math.round((Number(n)||0)/1048576);
    addEventListener("rooted-locale", voiceStatus);
    async function voiceStatus(){
      const status=$("aiVoiceStatus"),dl=$("aiVoiceDownload"),rm=$("aiVoiceRemove"),pick=$("aiVoiceModel");if(!status||!dl)return;
      clearTimeout(voiceTimer);
      let v;try{v=await R.json({cmd:"aiVoiceStatus"});}catch(e){status.textContent=(globalThis.RootedI18n?.t('settings.voiceInputIsAvailableInRooted') ?? "Голосовой ввод доступен в настоящем ROOTED: ")+e.message;dl.disabled=true;return;}
      const model=pick.value,info=v.models?.[model]||{},d=v.download;
      if(!v.helper){status.textContent=(globalThis.RootedI18n?.t('settings.thisBuildDoesnTIncludeRootedStt') ?? "В этой сборке нет модуля распознавания rooted_stt.exe. Голосовой ввод недоступен.");dl.disabled=true;rm.hidden=true;return;}
      if(d?.active){const pct=d.total?Math.floor(d.received*100/d.total):0;status.textContent=(globalThis.RootedI18n?.t('settings.downloadingModel') ?? "Скачиваю модель ")+d.model+": "+mb(d.received)+(d.total?(globalThis.RootedI18n?.t('data.of') ?? " из ")+mb(d.total)+(globalThis.RootedI18n?.t('settings.mb') ?? " МБ · ")+pct+" %":(globalThis.RootedI18n?.t('settings.mbLabel') ?? " МБ"));dl.textContent=(globalThis.RootedI18n?.t('common.cancelLabel') ?? "Отменить");dl.disabled=false;dl.dataset.mode="cancel";rm.hidden=true;voiceTimer=setTimeout(voiceStatus,700);return;}
      dl.dataset.mode=info.present?"ready":"download";dl.textContent=info.present?(globalThis.RootedI18n?.t('settings.modelReady') ?? "Модель готова"):(globalThis.RootedI18n?.t('settings.downloadModel') ?? "Скачать модель");dl.disabled=!!info.present;rm.hidden=!info.present;
      status.textContent=(d?.error&&d.model===model?d.error+". ":"")+(info.present
        ? (globalThis.RootedI18n?.t("settings.voiceModelReady",{model,size:mb(info.size)}) ?? "Модель "+model+" скачана ("+mb(info.size)+" МБ). Распознавание идёт на этом компьютере, аудио никуда не отправляется.")
        : (globalThis.RootedI18n?.t('settings.voiceModelMissing') ?? "Расшифровка идёт на этом компьютере, аудио никуда не отправляется. Модель скачивается один раз с huggingface.co."));
    }
    if($("aiVoiceModel"))$("aiVoiceModel").onchange=()=>{aiSet("aiVoiceModel",$("aiVoiceModel").value);voiceStatus();};
    if($("aiVoiceDownload"))$("aiVoiceDownload").onclick=async()=>{const b=$("aiVoiceDownload");try{if(b.dataset.mode==="cancel")await R.json({cmd:"aiVoiceCancel"});else await R.json({cmd:"aiVoiceDownload",model:$("aiVoiceModel").value});}catch(e){R.toast(e.message);}voiceStatus();};
    if($("aiVoiceRemove"))$("aiVoiceRemove").onclick=async()=>{if(!(await R.confirm({title:(globalThis.RootedI18n?.t('settings.removeTheSpeechModel') ?? "Удалить модель распознавания?"),text:(globalThis.RootedI18n?.t('settings.youCanDownloadItAgainAtAny') ?? "Её можно скачать снова в любой момент."),accept:(globalThis.RootedI18n?.t('common.delete') ?? "Удалить")})))return;try{await R.json({cmd:"aiVoiceRemove",model:$("aiVoiceModel").value});}catch(e){R.toast(e.message);}voiceStatus();};
    if($("uiScale"))$("uiScale").onchange=()=>R.query({cmd:"setSetting",k:"uiScale",v:$("uiScale").value}).then(()=>R.toast((globalThis.RootedI18n?.t('settings.interfaceScale') ?? "Масштаб интерфейса: ")+($("uiScale").value==="auto"?(globalThis.RootedI18n?.t('settings.matchWindows') ?? "как в Windows"):$("uiScale").value+" %"))).catch(e=>R.toast(e.message));
    errorPages.onchange=()=>R.query({cmd:"setSetting",k:"errorPages",v:errorPages.value}).catch(e=>R.toast(e.message));
    for(const key of ['displayName','motion']) $(key).onchange=async()=>{try{await R.query({cmd:'setSetting',k:key,v:$(key).value.trim()});await R.refreshPreferences();const ps=$('personalStatus');ps.textContent=(globalThis.RootedI18n?.t('settings.saved') ?? "Сохранено");clearTimeout(ps._t);ps._t=setTimeout(()=>{ps.textContent='';},1800);}catch(e){$('personalStatus').textContent=e.message;}};
    search.onchange = async () => {
      const next = search.value,
        old = model.search;
      search.disabled = true;
      try {
        await R.query({ cmd: "setSetting", k: "search", v: next });
        model.search = next;
      } catch (e) {
        search.value = old;
        R.toast(e.message);
      } finally {
        search.disabled = false;
      }
    };
    bar.onclick = async () => {
      if (bar.disabled) return;
      bar.disabled = true;
      const next = model.showBar === "1" ? "0" : "1";
      try {
        await R.query({ cmd: "setSetting", k: "showBar", v: next });
        model.showBar = next;
        bar.setAttribute("aria-checked", String(next === "1"));
      } catch (e) {
        R.toast(e.message);
      } finally {
        bar.disabled = false;
      }
    };
    for (const id of ["clearHistory", "clearBookmarks"]) {
      let busy = false;
      $(id).onclick = async () => {
        if (busy) return;
        busy = true;
        const marks = id === "clearBookmarks";
        let partial = false;
        try {
          if (
            !(await R.confirm({
              title: marks ? (globalThis.RootedI18n?.t('settings.deleteAllBookmarks') ?? "Удалить все закладки?") : (globalThis.RootedI18n?.t('data.clearBrowsingHistory') ?? "Очистить историю?"),
              text: marks
                ? (globalThis.RootedI18n?.t('settings.allSavedBookmarksWillBePermanentlyDeleted') ?? "Все сохранённые закладки будут удалены. Это действие нельзя отменить.")
                : (globalThis.RootedI18n?.t('data.thisWillPermanentlyRemoveAllRecordsOf') ?? "Все записи о посещённых сайтах будут удалены. Это действие нельзя отменить."),
              accept: marks ? (globalThis.RootedI18n?.t('settings.deleteAll') ?? "Удалить всё") : (globalThis.RootedI18n?.t('data.clear') ?? "Очистить"),
            }))
          )
            return;
          $(id).disabled = true;
          if (marks) {
            const data = await R.json({ cmd: "bookmarksList", q: "" });
            if (!Array.isArray(data.b)) throw new Error((globalThis.RootedI18n?.t('settings.couldnTLoadBookmarks') ?? "Не удалось получить закладки."));
            const seen = new Set();
            for (const b of data.b) {
              if (!b || typeof b.u !== "string" || seen.has(b.u)) continue;
              seen.add(b.u);
              await R.query({ cmd: "bookmarkToggle", url: b.u, title: b.t || "" });
              partial = true;
            }
          } else await R.query({ cmd: "historyClear" });
          R.toast(marks ? (globalThis.RootedI18n?.t('settings.bookmarksDeleted') ?? "Закладки удалены.") : (globalThis.RootedI18n?.t('data.browsingHistoryCleared') ?? "История очищена."));
        } catch (e) {
          R.toast(
            partial
              ? (globalThis.RootedI18n?.t('settings.couldnTDeleteAllBookmarksSomeMay') ?? "Очистка завершилась с ошибкой. Некоторые закладки могли остаться.")
              : e.message,
          );
        } finally {
          busy = false;
          $(id).disabled = false;
        }
      };
    }
    const localizeVersion = () => $("ver").textContent = R.preview
      ? (globalThis.RootedI18n?.t('settings.offlinePreview') ?? "Автономный предпросмотр")
      : R.native
        ? "Chromium " + (navigator.userAgent.match(/(?:Chrome|Chromium)\/([\d.]+)/)?.[1] || "")
        : (globalThis.RootedI18n?.t('settings.forTheRootedBrowser') ?? "Для браузера ROOTED");
    localizeVersion();
    addEventListener("rooted-locale", localizeVersion);
    load();
    // Variant C: под-сайдбар (scrollspy + поиск) и табы каналов уведомлений.
    // Только навигация/фильтр: значения настроек этот код не меняет.
    try {
      const subnav = document.querySelector(".settings-subnav");
      if (subnav) {
        // UI v2: categories are sub-items of the sidebar (.settings-subnav) plus a
        // horizontal copy (.settings-tabs) for narrow windows; both drive one state.
        const links = [...document.querySelectorAll(".settings-subnav [data-snav], .settings-tabs [data-snav]")];
        const groups = [...new Set(links.map((a) => a.dataset.snav))]
          .map((id) => document.getElementById(id))
          .filter(Boolean);
        function updateCrumb() {
          const active = links.find(a => a.getAttribute("aria-current") === "true");
          const crumb = $("settingsCrumb");
          if (crumb && active) crumb.textContent = active.textContent.trim();
        }
        // Updating a category name must not trigger navigation or reset filters.
        addEventListener("rooted-locale", updateCrumb);
        const mark = (id) => {
          links.forEach(a=>a.setAttribute("aria-current",String(a.dataset.snav===id)));
          updateCrumb();
          // Category navigation is a single pane; search temporarily shows matches across all panes.
          if(!$("settingsSearch")?.value.trim())groups.forEach(g=>g.hidden=g.id!==id);
        };
        // r8949-spy-pick-start: чистая функция выбора активной группы.
        // Активна та группа, чей верх ближе всего ВЫШЕ линии-анкера (верх вьюпорта
        // + запас). Не зависит от DOM — тестируется в settings_spy_offline.mjs.
        const rootedSettingsPick = (tops, y) => {
          let active = tops.length ? tops[0].id : "";
          for (const g of tops) {
            if (g.top <= y) active = g.id;
            else break;
          }
          return active;
        };
        // r8949-spy-pick-end
        let spyLockUntil = 0;
        const spyAnchor = 120;
        const spyUpdate = () => {
          if (!groups.length) return;
          const y =
            (window.scrollY || document.documentElement.scrollTop || 0) +
            spyAnchor;
          const tops = groups
            .filter((g) => !g.hidden)
            .map((g) => ({ id: g.id, top: g.getBoundingClientRect().top + (window.scrollY || document.documentElement.scrollTop || 0) }));
          if (tops.length) mark(rootedSettingsPick(tops, y));
        };
        let spyQueued = false;
        const spySchedule = () => {
          if (spyQueued) return;
          spyQueued = true;
          requestAnimationFrame(() => {
            spyQueued = false;
            // Клик уже подсветил цель и ведёт плавный скролл: не перебиваем,
            // пока скролл не успокоится или не истечёт таймаут.
            if (Date.now() < spyLockUntil) return;
            try {
              spyUpdate();
            } catch (_) {}
          });
        };
        links.forEach((a) =>
          a.addEventListener("click", (e) => {
            e.preventDefault();
            const t = document.getElementById(a.dataset.snav);
            if (!t) return;
            if($("settingsSearch")?.value.trim()){
              $("settingsSearch").value="";
              document.querySelectorAll('.settings-content [data-search-hidden]').forEach(n=>delete n.dataset.searchHidden);
              links.forEach(link=>link.classList.remove('is-dim'));
              if($("settingsEmpty"))$("settingsEmpty").hidden=true;
            }
            mark(a.dataset.snav);
            spyLockUntil = Date.now() + 900;
            try {
              history.replaceState(null, "", "#" + a.dataset.snav);
            } catch (_) {}
            try {
              t.scrollIntoView({ behavior: "smooth", block: "start" });
            } catch (_) {
              t.scrollIntoView();
            }
          }),
        );
        // In-page shortcuts to a category (e.g. «MCP-серверы → Открыть»).
        document.querySelectorAll("[data-snav-jump]").forEach((b) =>
          b.addEventListener("click", (e) => {
            const link = links.find((a) => a.dataset.snav === b.dataset.snavJump);
            if (!link) return;
            e.preventDefault();
            link.click();
          }),
        );
        if (groups.length) {
          addEventListener("scroll", spySchedule, { passive: true });
          addEventListener("resize", spySchedule);
          spySchedule();
        }
        // Поиск-фильтр по строкам настроек. В селектор входят ВСЕ интерактивные
        // единицы, включая секцию сброса (.danger-row, .about): иначе у группы
        // ноль известных строк и она ложно прячется целиком (BUGS-r8951 §1).
        const input = $("settingsSearch"), empty = $("settingsEmpty");
        const content = document.querySelector(".settings-content");
        const rows = () => [
          ...document.querySelectorAll(
            ".settings-content .setting-row, .settings-content .p6-settings-link, #notificationSettings .notify-toggle-row, #notificationSettings .notification-field, #settingsModuleSections .settings-module-card, #s-danger .danger-row, #s-danger .about",
          ),
        ];
        const norm = (s) =>
          String(s || "").toLocaleLowerCase("ru-RU").replace(/ё/g, "е");
        if (input) {
          let timer = 0;
          input.addEventListener("input", () => {
            clearTimeout(timer);
            timer = setTimeout(() => {
              const q = norm(input.value).trim();
              let visibleGroups = 0;
              for (const g of groups) {
                let shown = 0;
                for (const r of rows().filter((x) => g.contains(x))) {
                  const hit = !q || norm(r.textContent).includes(q);
                  r.dataset.searchHidden = String(!hit);
                  if (hit && !r.hidden) shown++;
                }
                // Панели без видимых строк скрываем целиком.
                for (const p of g.querySelectorAll(".panel")) {
                  const items = [...p.querySelectorAll(".setting-row, .notify-toggle-row, .notification-field, .p6-settings-link, .danger-row")];
                  if (items.length) p.dataset.searchHidden = String(items.every((x) => x.hidden || x.dataset.searchHidden === 'true'));
                }
                const any = shown > 0;
                g.hidden = !any;
                if (any) visibleGroups++;
                links.filter((a) => a.dataset.snav === g.id).forEach((link) => link.classList.toggle("is-dim", !any));
              }
              if (empty) empty.hidden = visibleGroups > 0;
              if (!q) {
                mark(groups[0]?.id || "");
                // Мягкий возврат строк после очистки (BUGS-r8951 §3): пакетно
                // сняли hidden выше — проигрываем короткий opacity-fade групп.
                try {
                  if (content && !matchMedia("(prefers-reduced-motion: reduce)").matches) {
                    content.classList.remove("filter-restore");
                    void content.offsetWidth;
                    content.classList.add("filter-restore");
                    setTimeout(() => content.classList.remove("filter-restore"), 240);
                  }
                } catch (_) {}
              }
            }, 160);
          });
        }
        // Глубокие ссылки: #s-main … #s-danger, #notifications(-telegram/-discord).
        const hash = String(location.hash || "").replace(/^#/, "");
        const tabFor = (name) =>
          name === "discord" ? "discord" : "telegram";
        if (/^s-/.test(hash) || hash.startsWith("notifications")) {
          const target =
            document.getElementById(hash.split("-")[0] === "notifications" ? "notifications-title" : hash) ||
            document.getElementById("notifications-title");
          if (target && /^s-/.test(hash)) {
            mark(hash);
            setTimeout(() => target.scrollIntoView({ block: "start" }), 60);
          } else if (target) {
            mark(target.closest('.settings-group')?.id || 's-ai');
            setTimeout(() => target.scrollIntoView({ block: "start" }), 60);
          }
        } else if (hash && document.getElementById(hash)?.closest(".settings-group")) {
          // Any anchor inside a group (e.g. #mcp from the AI setup card).
          const target = document.getElementById(hash);
          mark(target.closest(".settings-group").id);
          setTimeout(() => target.scrollIntoView({ block: "start" }), 60);
        } else if (groups.length) mark(groups[0].id);
      }
      // Табы Telegram/Discord: стрелки + клик, выбор запоминается локально.
      const tabs = [...document.querySelectorAll('.notify-tabs [role="tab"]')];
      if (tabs.length) {
        const panels = tabs
          .map((t) => document.getElementById(t.getAttribute("aria-controls")))
          .filter(Boolean);
        window.selectNotifyTab = selectNotifyTab;
        function selectNotifyTab(name) {
          for (const t of tabs) {
            const on = t.id === "notify-tab-" + name;
            t.setAttribute("aria-selected", String(on));
            t.tabIndex = on ? 0 : -1;
            const p = document.getElementById(t.getAttribute("aria-controls"));
            if (p) p.hidden = !on;
          }
          try {
            localStorage.setItem("rooted.notify.tab.v1", name);
          } catch (_) {}
        }
        tabs.forEach((t, i) => {
          t.addEventListener("click", () =>
            selectNotifyTab(t.id === "notify-tab-discord" ? "discord" : "telegram"),
          );
          t.addEventListener("keydown", (e) => {
            if (e.key !== "ArrowRight" && e.key !== "ArrowLeft") return;
            e.preventDefault();
            const next = tabs[(i + (e.key === "ArrowRight" ? 1 : -1) + tabs.length) % tabs.length];
            selectNotifyTab(next.id === "notify-tab-discord" ? "discord" : "telegram");
            next.focus();
          });
        });
        let saved = "";
        try {
          saved = localStorage.getItem("rooted.notify.tab.v1") || "";
        } catch (_) {}
        const requestedTab=location.hash.endsWith('-discord')?'discord':location.hash.endsWith('-telegram')?'telegram':saved;
        selectNotifyTab(requestedTab === "discord" ? "discord" : "telegram");
        void panels;
      }
      // 8.9.9.9: отметка «✓» с полосой после изменения убрана (BUGS-8.9.9.8 C1):
      // она сдвигала вёрстку строки; подтверждение — сам контрол и тосты.
    } catch (_) {}
  }
  if (page === "menu") {
    let busy = false;
    addEventListener("rooted-native",e=>{if(e.detail?.type==="panelMotion"&&e.detail.show){busy=false;document.body.classList.remove("closing");}});
    const commands = {
      newtab: { cmd: "newTab", url: "" },
      newwindow: { cmd: "newWindow" },
      newprivate: { cmd: "newPrivateWindow" },
      history: { cmd: "navigate", url: "rooted://history" },
      bookmarks: { cmd: "navigate", url: "rooted://bookmarks" },
      downloads: { cmd: "navigate", url: "rooted://downloads" },
      automation: { cmd: "navigate", url: "rooted://automation" },
      modules: { cmd: "navigate", url: "rooted://modules" },
      design: { cmd: "navigate", url: "rooted://design" },
      settings: { cmd: "navigate", url: "rooted://settings" },
      passwords: { cmd: "navigate", url: "rooted://passwords" },
    };
    async function run(action) {
      if (busy) return;
      busy = true;
      if (action === "clearhistory") {
        const ok = await R.confirm({
          title: (globalThis.RootedI18n?.t('data.clearBrowsingHistory') ?? "Очистить историю?"),
          text: (globalThis.RootedI18n?.t('data.thisWillPermanentlyRemoveAllRecordsOf') ?? "Все записи о посещённых сайтах будут удалены. Это действие нельзя отменить."),
          accept: (globalThis.RootedI18n?.t('data.clear') ?? "Очистить"),
        });
        if (!ok) {
          busy = false;
          return;
        }
      }
      if(R.preview)await R.panelMotion(false);
      if (action === "clearhistory") R.send({ cmd: "historyClear" });
      else if (commands[action]) R.send(commands[action]);
      R.send({ cmd: "menuClose" });
    }
    document.querySelectorAll("[data-act]").forEach((b) => (b.onclick = () => run(b.dataset.act)));
    $("menuClose").onclick = () => run("close");
    queueMicrotask(()=>R.send({cmd:"popupReady",page:"menu"}));
    document.addEventListener("keydown", (e) => {
      if (document.querySelector("dialog[open]")) return;
      if (e.key === "Escape") {
        e.preventDefault();
        run("close");
      }
      if (e.key === "ArrowDown" || e.key === "ArrowUp") {
        e.preventDefault();
        const b = [...document.querySelectorAll("[data-act]")],
          i = b.indexOf(document.activeElement),
          step = e.key === "ArrowDown" ? 1 : -1;
        b[i < 0 ? (step === 1 ? 0 : b.length - 1) : (i + step + b.length) % b.length].focus();
      }
    });
  }
  if (page === "session" || page === "confirm") {
    const restoring = page === "session";
    let sent = false;
    function count(v) {
      const n = Number(v);
      $("count").textContent =
        v !== null && v !== undefined && Number.isFinite(n) && n >= 0 ? String(Math.floor(n)) : "?";
    }
    count(window.__ROOTED_PREVIEW_COUNT__ ?? new URLSearchParams(location.search).get("count"));
    if (restoring) {
      // r8955 restore bar: plural form, a short host list and letter avatars.
      const n = Number($("count").textContent);
      const word = !Number.isFinite(n) ? "вкладок" : n % 100 >= 11 && n % 100 <= 14 ? "вкладок" : n % 10 === 1 ? "вкладка" : n % 10 >= 2 && n % 10 <= 4 ? "вкладки" : "вкладок";
      const raw = String(window.__ROOTED_PREVIEW_HOSTS__ ?? new URLSearchParams(location.search).get("hosts") ?? "");
      const hosts = raw.split(",").map((h) => h.trim()).filter((h) => h !== "app" && /^[\p{L}\p{N}.-]{1,80}$/u.test(h)).slice(0, 4);
      const remaining = (Number.isFinite(n) ? Math.max(0, n - hosts.length) : 0) + Math.max(0, hosts.length - 2);
      function labelSession() {
        const i18n = globalThis.RootedI18n;
        $("countWord").textContent = i18n?.locale === "en-US"
          ? i18n.t(n === 1 ? "session.singleTab" : "session.multipleTabs") : word;
        if (hosts.length) {
          const suffix = remaining > 0
            ? (i18n?.t("session.remaining", {count:remaining}) ?? " и ещё " + remaining)
            : "";
          $("sessionHosts").textContent = " · " + hosts.slice(0, 2).join(", ") + suffix;
        }
      }
      labelSession();
      addEventListener("rooted-locale", labelSession);
      if (hosts.length) {
        for (const host of hosts) {
          const dot = document.createElement("span");
          let hash = 0;
          for (const ch of host) hash = (hash * 31 + ch.codePointAt(0)) % 360;
          dot.className = "session-site";
          dot.style.setProperty("--site-hue", String(hash));
          dot.innerHTML = R.icon("globe");
          dot.title = host;
          $("sessionSites").append(dot);
        }
      }
    }
    if (restoring) R.json({ cmd: "sessionInfo" }).then(info => {
      if (!Array.isArray(info.sites)) return;
      const sites = $("sessionSites");
      sites.replaceChildren();
      for (const site of info.sites.slice(0, 4)) {
        const dot = document.createElement("span");
        dot.className = "session-site";
        dot.title = site.host || (globalThis.RootedI18n?.t('common.site') ?? "Сайт");
        const fallback = () => { dot.innerHTML = R.icon("globe"); };
        fallback();
        // Only native cached raster icons: reopening the browser must not
        // contact sites from the old session before the user restores it.
        if (/^data:image\/(png|jpeg|gif|webp|x-icon|vnd\.microsoft\.icon);base64,/i.test(site.fav || "")) {
          const img = document.createElement("img");
          img.alt = "";
          img.onload = () => dot.replaceChildren(img);
          img.onerror = fallback;
          img.src = site.fav;
        }
        sites.append(dot);
      }
    }).catch(() => {});
    function unlock() {
      sent = false;
      $("yes").disabled = $("no").disabled = false;
    }
    async function choose(yes) {
      if (sent) return;
      sent = true;
      $("yes").disabled = $("no").disabled = true;
      if(restoring&&R.preview)await R.panelMotion(false);
      const delivered = R.send({
        cmd: restoring ? (yes ? "restoreSession" : "discardSession") : yes ? "closeYes" : "closeNo",
      });
      if (!delivered) unlock();
    }
    $("yes").onclick = () => choose(true);
    $("no").onclick = () => choose(false);
    // 8.9.10.16 (OWNER-REQUESTS 0б, hypothesis 3): the buttons are disabled
    // after a choice; the confirmClose event re-enables them on the next show.
    // The native show event does it too, so a lost or late event can never
    // leave a dim, dead card on screen.
    addEventListener("rooted-osr-shown", unlock);
    document.addEventListener("keydown", (e) => {
      if (e.repeat) return;
      if (e.key === "Escape") {
        e.preventDefault();
        choose(false);
      }
      if (!restoring && e.key === "Enter" && !e.target.closest("button")) {
        e.preventDefault();
        choose(false);
      }
    });
    window.__rootedEvent = (json) => {
      try {
        const e = typeof json === "string" ? JSON.parse(json) : json;
        if (e?.type === "confirmClose") { count(e.count); unlock(); }
      } catch (_) {}
    };
    if (!restoring) requestAnimationFrame(() => $("no").focus());
    if(restoring)queueMicrotask(()=>R.send({cmd:"popupReady",page:"session"}));
  }
})();

;(()=>{"use strict";const R=window.RootedUI,$=id=>document.getElementById(id),page=document.body.dataset.page;
const esc=s=>String(s??"").replace(/[&<>"']/g,c=>({"&":"&amp;","<":"&lt;",">":"&gt;",'"':"&quot;","'":"&#39;"}[c]));
if(page==="import"){
  R.sectionActive("import");
  let busy=false, operation="", generation=0;
  const box=$("importBrowsers"), result=$("importResult"), progress=$("importProgress");
  // Keep the header warning; the status belongs below the progress bar.
  const stage=progress.querySelector("progress + span");
  const disabledTypes=new WeakMap([...document.querySelectorAll("[data-import-type]")].map(input=>[input,input.disabled]));
  const cancel=document.createElement("button"), status=document.createElement("button");
  cancel.id="importCancel"; cancel.type="button"; cancel.textContent=(globalThis.RootedI18n?.t('import.cancelImport') ?? "Отменить импорт"); cancel.hidden=true;
  status.id="importStatus"; status.type="button"; status.textContent=(globalThis.RootedI18n?.t('import.checkImportStatus') ?? "Проверить статус импорта"); status.hidden=true;
  $("importStart").parentNode.append(cancel,status);
  const known=n=>typeof n==="number"&&Number.isFinite(n)&&n>=0;
  const count=n=>known(n)?n.toLocaleString(globalThis.RootedI18n?.locale||"ru-RU"):(globalThis.RootedI18n?.t('import.unavailable') ?? "Недоступно");
  const reasons={source_missing:(globalThis.RootedI18n?.t('import.noEntriesYetTheFileHasnT') ?? "Файл ещё не создан — записей нет"),source_access_failed:(globalThis.RootedI18n?.t('import.canTAccessTheProfileFile') ?? "Нет доступа к файлу профиля"),sqlite_unavailable:(globalThis.RootedI18n?.t('import.sqliteIsUnavailable') ?? "Системный компонент SQLite недоступен"),database_open_failed:(globalThis.RootedI18n?.t('import.canTOpenTheDatabaseCloseThe') ?? "База не открывается: закройте исходный браузер и повторите"),wal_snapshot_init_failed:(globalThis.RootedI18n?.t('import.canTReadTheDatabaseSnapshot') ?? "Не удалось прочитать снимок базы"),wal_snapshot_failed_close_source_browser:(globalThis.RootedI18n?.t('import.databaseBusyOrWalUnavailableCloseThe') ?? "База занята или WAL недоступен: закройте исходный браузер"),database_prepare_failed:(globalThis.RootedI18n?.t('import.tableMissingOrUnsupportedDatabaseFormat') ?? "Таблица отсутствует или формат базы не поддерживается"),database_step_failed:(globalThis.RootedI18n?.t('import.databaseReadError') ?? "Ошибка чтения базы"),bookmarks_read_failed:(globalThis.RootedI18n?.t('import.canTReadTheBookmarksFile') ?? "Не удалось прочитать файл закладок"),firefox_nss_unsupported:(globalThis.RootedI18n?.t('import.directImportOfFirefoxPasswordsIsnT') ?? "Прямой импорт паролей Firefox не поддерживается — используйте CSV"),
    unsupported_transfer_format:(globalThis.RootedI18n?.t('import.theTransferFileWasCreatedByA') ?? "Файл переноса создан другой версией расширения или повреждён"),invalid_transfer_file:(globalThis.RootedI18n?.t('import.unrecognizedRootedTransferFileFormat') ?? "Это не файл переноса ROOTED: структура не распознана"),invalid_transfer_encoding:(globalThis.RootedI18n?.t('import.canTDecodeTransferFileFields') ?? "Не удалось декодировать поля файла переноса"),transfer_read_failed:(globalThis.RootedI18n?.t('import.canTReadTheTransferFile') ?? "Файл переноса не читается"),transfer_file_too_large:(globalThis.RootedI18n?.t('import.theTransferFileIsTooLarge') ?? "Файл переноса слишком большой"),wrong_transfer_password_or_damaged_file:(globalThis.RootedI18n?.t('import.theTransferPasswordIsIncorrectOrThe') ?? "Неверный пароль файла переноса или файл повреждён"),invalid_transfer_payload:(globalThis.RootedI18n?.t('import.theTransferFileIsDamaged') ?? "Содержимое файла переноса повреждено"),explicit_transfer_consent_required:(globalThis.RootedI18n?.t('import.transferConsentNotConfirmed') ?? "Не подтверждено согласие на перенос"),transfer_path_unavailable:(globalThis.RootedI18n?.t('import.theSelectedFilePathIsUnavailable') ?? "Путь к выбранному файлу недоступен"),file_dialog_unavailable:(globalThis.RootedI18n?.t('import.theSystemFilePickerIsUnavailable') ?? "Системный выбор файла недоступен"),worker_unavailable:(globalThis.RootedI18n?.t('import.theBackgroundImportThreadIsUnavailable') ?? "Фоновый поток импорта недоступен"),import_already_running:(globalThis.RootedI18n?.t('import.waitForTheCurrentImportToFinish') ?? "Дождитесь завершения текущего импорта"),password_csv_read_failed:(globalThis.RootedI18n?.t('import.canTReadTheCsv') ?? "CSV не читается"),expected_browser_password_csv:(globalThis.RootedI18n?.t('import.theCsvIsnTABrowserPassword') ?? "Это не CSV-экспорт паролей браузера: нет нужных колонок"),empty_password_csv:(globalThis.RootedI18n?.t('import.theCsvIsEmpty') ?? "CSV пустой"),truncated_password_csv:(globalThis.RootedI18n?.t('import.theCsvEndsPartwayThroughARecord') ?? "CSV оборван в середине записи"),password_csv_too_large:(globalThis.RootedI18n?.t('import.theCsvIsTooLarge') ?? "CSV слишком большой"),invalid_csv_encoding:(globalThis.RootedI18n?.t('import.theCsvContainsInvalidCharacters') ?? "CSV содержит недопустимые символы"),v20_key_unavailable:(globalThis.RootedI18n?.t('import.appBoundV20BrowserKeyUnavailable') ?? "App-Bound v20: ключ браузера недоступен — используйте перенос через расширение"),v20_elevator_failed:(globalThis.RootedI18n?.t('import.appBoundV20BrowserServiceDeniedAccess') ?? "App-Bound v20: сервис браузера отказал в ключе — используйте перенос через расширение")};
  // Only known, first-party issue codes are labels. Keep unknown values
  // literal in both profile cards and the completed report.
  const issueLabels={
    unknown_or_stale_profile: "Выбранный профиль больше недоступен. Обновите список и выберите профиль заново.",
    unsupported_selection: "Этот тип данных не поддерживается. Проверьте, что выбрано для импорта.",
    empty_selection_scan_first: "Обновите список, затем выберите профиль и хотя бы один тип данных.",
    source_read_failed: "Не удалось прочитать данные из выбранного источника.",
    import_read_failed: "Не удалось прочитать данные для импорта.",
    ui_task_unavailable: "Браузер не смог продолжить импорт.",
    bookmarks_path_unavailable: "Путь к выбранному файлу закладок недоступен.",
    bookmarks_file_too_large: "Файл закладок слишком большой.",
    too_many_bookmarks: "В HTML-файле слишком много закладок.",
    database_count_missing: "База данных не вернула количество записей.",
    database_count_invalid: "Некорректное количество записей в базе.",
    snapshot_open_failed: "Не удалось открыть снимок базы данных.",
    invalid_text_column: "Неожиданный формат текстового поля в базе данных.",
    invalid_integer_column: "Неожиданный формат числа в базе данных.",
    database_text_failed: "Не удалось прочитать текстовое поле в базе данных.",
    missing_cookie_table: "В источнике нет таблицы файлов cookie.",
    unsupported_cookie_schema: "Формат таблицы файлов cookie не поддерживается.",
    cookie_version_missing: "Не указана версия базы данных cookie.",
    cookie_version_invalid: "Некорректная версия базы данных cookie.",
    invalid_encrypted_cookie_column: "Неожиданный формат сохранённых данных cookie.",
    cookie_manager_unavailable: "Хранилище cookie в браузере недоступно.",
    cookie_flush_not_scheduled: "Браузер не смог начать сохранение cookie на диск."
  };
  function issueText(code){
    if(typeof code!=="string")return "";
    if(Object.hasOwn(reasons,code))return reasons[code];
    if(Object.hasOwn(issueLabels,code))return globalThis.RootedI18n?.t("import.issue."+code) ?? issueLabels[code];
    const skipped=/^html_bookmarks_skipped:([1-9][0-9]*)$/.exec(code);
    if(skipped)return globalThis.RootedI18n?.t("import.htmlSkipped",{count:skipped[1]}) ?? "Пропущено HTML-закладок: "+skipped[1]+".";
    return "";
  }
  const reason=code=>issueText(code)||(code?(globalThis.RootedI18n?.t('import.error') ?? "Ошибка: ")+code:"");
  const phases={selecting:(globalThis.RootedI18n?.t('import.choosingAFile') ?? "выбор файла"),reading:(globalThis.RootedI18n?.t('import.readingSources') ?? "чтение источников"),applying:(globalThis.RootedI18n?.t('import.importingRecords') ?? "импорт записей"),flushing:(globalThis.RootedI18n?.t('import.savingCookies') ?? "сохранение cookies")};
  const bridgeErrors={
    "No owned import operation.":(globalThis.RootedI18n?.t('import.noImportIsRunningInThisTab') ?? "В этой вкладке нет активного импорта."),
    "Unknown import command.":(globalThis.RootedI18n?.t('import.unknownImportCommand') ?? "Неизвестная команда импорта."),
    "Wait for the current import or scan to finish.":(globalThis.RootedI18n?.t('import.waitForTheImportOrProfileScan') ?? "Дождитесь завершения импорта или поиска профилей."),
    "Could not start import.":(globalThis.RootedI18n?.t('import.couldnTStartTheImport') ?? "Не удалось начать импорт.")
  };
  const localLabel=(key,text)=>globalThis.RootedI18n?.sourceMatches?.(key,text) ? globalThis.RootedI18n.t(key) : text;
  function errorText(e){
    const text=e?.message||String(e);
    if(Object.hasOwn(bridgeErrors,text))return bridgeErrors[text];
    return issueText(text)||localLabel("import.inactivePage",text);
  }
  function message(text){result.hidden=false;result.textContent=text}
  function setBusy(value,kind=""){
    busy=value; operation=kind;
    for(const id of ["importStart","importRefresh","importHtml","importCookieTransfer","importPasswordsCsv"]){const button=$(id);if(button)button.disabled=value;}
    for(const input of document.querySelectorAll(".import-profile,[data-import-type]"))input.disabled=value||disabledTypes.get(input)===true;
    box.setAttribute("aria-busy",String(value));
    cancel.hidden=status.hidden=!(value&&kind==="run");
    cancel.disabled=false; status.disabled=false;
    if(!value)progress.hidden=true;
  }
  function showReport(d){
    if(!d||d.completed!==true)throw new Error((globalThis.RootedI18n?.t('import.theBrowserHasnTConfirmedCompletionCheck') ?? "Нативное завершение не подтверждено. Проверьте статус импорта; не запускайте новый."));
    const heading=d.cancelled?(d.phase==="selecting"?(globalThis.RootedI18n?.t('import.importCanceledNoFileSelectedEarlierChanges') ?? "Импорт отменён: файл не выбран. Принятые ранее изменения не откатываются."):(globalThis.RootedI18n?.t('import.importCanceledEarlierChangesRemain') ?? "Импорт отменён. Принятые ранее изменения не откатываются.")):d.ok&&!d.partial?(globalThis.RootedI18n?.t('import.importComplete') ?? "Импорт завершён"):(globalThis.RootedI18n?.t('import.importCompletedWithSkippedItemsOrErrors') ?? "Импорт завершён с пропусками или ошибками");
    const lines=[heading,
      globalThis.RootedI18n?.t('import.acceptedSummary', {
        bookmarks:count(d.bookmarks), history:count(d.history), cookies:count(d.cookies), passwords:count(d.passwords)
      }) ?? `Принято закладок: ${count(d.bookmarks)}; истории: ${count(d.history)}; cookies: ${count(d.cookies)}; паролей: ${count(d.passwords)} (включая уже сохранённые точные совпадения).`,
      globalThis.RootedI18n?.t('import.unsupportedSummary', {
        unsupportedCookies:count(d.unsupportedCookies), unsupportedPasswords:count(d.unsupportedPasswords), decryptErrorsCookies:count(d.decryptErrorsCookies), decryptErrorsPasswords:count(d.decryptErrorsPasswords), hostDigestErrors:count(d.hostDigestErrors)
      }) ?? `Пропущено из-за App-Bound v20 (прямой импорт не поддерживается): cookies ${count(d.unsupportedCookies)}, паролей ${count(d.unsupportedPasswords)}. Используйте перенос cookies через расширение исходного браузера / CSV для паролей. Другие ошибки расшифровки: cookies ${count(d.decryptErrorsCookies)}, паролей ${count(d.decryptErrorsPasswords)}; ошибки проверки домена: ${count(d.hostDigestErrors)}.`,
      globalThis.RootedI18n?.t('import.skippedSummary', {
        skippedIsolationCookies:count(d.skippedIsolationCookies), expiredCookies:count(d.expiredCookies), invalidCookies:count(d.invalidCookies), rejectedCookies:count(d.rejectedCookies)
      }) ?? `Пропущено изолированных cookies: ${count(d.skippedIsolationCookies)}; с истёкшим сроком: ${count(d.expiredCookies)}; некорректных: ${count(d.invalidCookies)}; отклонено CEF: ${count(d.rejectedCookies)}.`,
      globalThis.RootedI18n?.t('import.errorSummary', {
        dbErrors:count(d.dbErrors), readErrors:count(d.readErrors), passwordStoreErrors:count(d.passwordStoreErrors), rejectedPasswords:count(d.rejectedPasswords), unsupportedSources:count(d.unsupportedSources)
      }) ?? `Ошибки базы: ${count(d.dbErrors)}; ошибки чтения: ${count(d.readErrors)}; сбои хранилища паролей: ${count(d.passwordStoreErrors)}; отклонено хранилищем паролей: ${count(d.rejectedPasswords)}; неподдерживаемые источники: ${count(d.unsupportedSources)}.`];
    if(d.flushFailed)lines.push((globalThis.RootedI18n?.t('import.cookieStorageHasnTBeenFlushedTo') ?? "Сохранение cookies не подтверждено: сброс хранилища не запланирован. Счётчик принятых cookies не гарантирует запись на диск."));
    else if(d.cookiesFlushed)lines.push((globalThis.RootedI18n?.t('import.cookiesSavedSessionCookiesLastOnlyFor') ?? "Хранилище cookies сохранено. Сеансовые cookies действуют только до конца текущего сеанса."));
    else if(d.cookiesQueued>0)lines.push((globalThis.RootedI18n?.t('import.savingCookiesToDiskHasnTBeen') ?? "Сохранение cookies на диск ещё не подтверждено."));
    for(const issue of Array.isArray(d.errors)?d.errors:[])lines.push(`${issue.type==="cookies"||issue.type==="passwords"||issue.type==="bookmarks"||issue.type==="history"?(globalThis.RootedI18n?.t('import.import') ?? "Импорт"):(globalThis.RootedI18n?.t('import.transfer') ?? "Перенос")}: ${reason(issue.code)||(globalThis.RootedI18n?.t('import.unknownError') ?? "Неизвестная ошибка")}`);
    message(lines.join("\n"));
  }
  function unknown(e){
    message(globalThis.RootedI18n?.t('import.notConfirmed',{error:errorText(e)}) ?? `Неизвестное состояние завершения: ${errorText(e)}. Часть данных могла уже быть принята. Управление заблокировано: проверьте статус или отмените импорт. Таймаут не означает «ноль импортировано» и не означает отмену.`);
    stage.textContent=(globalThis.RootedI18n?.t('import.waitingForBrowserConfirmation') ?? "Ждём подтверждения от браузера");
  }
  let scanOk=false;
  async function load(){
    if(busy)return;
    setBusy(true,"scan");
    try{
      const scan=await R.json("importScan",{}, {timeout:120000});
      if(scan.cancelled||scan.readErrors||scan.error)throw new Error(scan.error||(globalThis.RootedI18n?.t('import.couldnTFinishScanningProfilesRefreshThe') ?? "Сканирование профилей не завершилось. Обновите список."));
      const browsers=Array.isArray(scan.browsers)?scan.browsers:[];
      $("importNotice").hidden=!scan.cookieNotice; $("importNotice").textContent=localLabel("import.scanNotice",scan.cookieNotice||"");
      $("importSummary").textContent=`${(globalThis.RootedI18n?.t('import.found') ?? "Найдено профилей: ")}${browsers.length}${scan.dbErrors?(globalThis.RootedI18n?.t('import.someDataIsUnavailableSeeTheProfile') ?? "; часть данных недоступна — причины указаны в карточках"):""}`;
      box.innerHTML=browsers.map((x,i)=>{
        const fields=[[(globalThis.RootedI18n?.t('common.bookmarks') ?? "Закладки"),"bookmarks"],[(globalThis.RootedI18n?.t('common.history') ?? "История"),"history"],["Cookies","cookies"],[(globalThis.RootedI18n?.t('import.passwords') ?? "Пароли"),"passwords"]];
        const total=fields.every(([,key])=>known(x[key]))?fields.reduce((sum,[,key])=>sum+x[key],0):null;
        const short=n=>known(n)?n.toLocaleString(globalThis.RootedI18n?.locale||"ru-RU"):"—";
        const notes=[];
        const cells=fields.map(([label,key])=>{const why=reason(x[key+"Error"]||x[key+"Status"]);if(why)notes.push(`<span><strong>${label}:</strong> ${esc(why)}</span>`);return `<div class="import-count${why?" has-issue":""}"${why?` title="${esc(why)}"`:""}><strong>${short(x[key])}</strong><small>${label}</small>${why?'<i class="import-count-dot" aria-hidden="true"></i>':""}</div>`}).join("");
        const mark=x.icon?`<img class="import-browser-icon" alt="" width="38" height="38" data-icon="${esc(x.icon)}">`:`<span class="import-browser-mark">${esc((x.name||"?").slice(0,1))}</span>`;
        return `<article class="import-card"><header><label class="import-profile-head"><input class="import-profile" type="checkbox" data-id="${esc(x.id)}" ${i===0?"checked":""} disabled>${mark}<span><strong>${esc(x.name)}</strong><small>${esc((x.kind==="firefox"?(globalThis.RootedI18n?.t('import.firefoxProfile') ?? "Профиль Firefox"):(globalThis.RootedI18n?.t('import.chromiumProfile') ?? "Профиль Chromium"))+(x.version?" · "+x.version:""))}</small></span></label><span class="p6-chip">${known(total)?(globalThis.RootedI18n?.t("import.entryCount",{count:total}) ?? count(total)+" записей"):(globalThis.RootedI18n?.t('import.unavailableCount') ?? "Часть данных недоступна")}</span></header><div class="import-counts">${cells}</div>${notes.length?`<div class="import-count-notes">${notes.join("")}</div>`:""}<footer title="${esc(x.profile)}"><span>${esc(x.profile)}</span><em>${(globalThis.RootedI18n?.t('import.readOnly') ?? "Только чтение файлов профиля")}</em></footer></article>`;
      }).join("")||'<div class="import-result">' + (globalThis.RootedI18n?.t('import.noProfiles') ?? "Поддерживаемые профили не найдены. Можно импортировать закладки из HTML.") + '</div>';
      // The brand icon is a runtime data URI from the native scan, not a static
      // rooted:// file reference; assign it after render so the URL whitelist
      // scanner only ever sees real file references.
      for(const img of box.querySelectorAll("img[data-icon]")){img.src=img.dataset.icon;img.removeAttribute("data-icon");}
      scanOk=true;
      applySetupHandoff();
    }catch(e){box.textContent=errorText(e)}finally{setBusy(false)}
  }
  // Installer first run (HKCU\Software\Rooted\Setup, consumed natively once):
  // preselect the browser chosen in the installer and/or show where the
  // transfer extension lives. A reused profile never gets this offer.
  let setupHandoff=null;
  const setupReady=R.json({cmd:"setupHandoff"}).then(x=>{setupHandoff=x&&x.present&&!x.profileReused?x:null}).catch(()=>{});
  async function applySetupHandoff(){
    await setupReady; const h=setupHandoff; if(!h)return; setupHandoff=null;
    const from=String(h.importFrom||"").toLowerCase(), names={chrome:"chrome",edge:"edge",brave:"brave",firefox:"firefox",opera:"opera",vivaldi:"vivaldi",yandex:"yandex"};
    const parts=[];
    if(from&&names[from]){
      let hit=false;
      for(const article of box.querySelectorAll(".import-card")){const input=article.querySelector(".import-profile"),name=(article.querySelector("strong")?.textContent||"").toLowerCase();if(!input)continue;const match=name.includes(names[from]);input.checked=match&&!hit;hit=hit||match;}
      parts.push(hit?(globalThis.RootedI18n?.t('import.theInstallerSelectedAProfileReviewIt') ?? "Установщик: выбран профиль для импорта — проверьте и нажмите «Начать импорт»."):(globalThis.RootedI18n?.t('import.theBrowserSelectedInTheInstallerWasn') ?? "Установщик: выбранный браузер не найден на этом компьютере."));
    }
    if(h.transferExtension){
      const path=h.extensionDir||(globalThis.RootedI18n?.t("import.setupExtensionFolder") ?? "папка transfer-extension рядом с rooted.exe");
      parts.push(globalThis.RootedI18n?.t("import.setupExtension",{path}) ?? "Расширение переноса cookies: chrome://extensions → «Режим разработчика» → «Загрузить распакованное» → "+path+".");
    }
    if(parts.length){const note=document.createElement("p");note.className="import-result import-setup-note";note.setAttribute("role","status");note.textContent=parts.join(" ");box.before(note)}
    R.json({cmd:"setupHandoffDone"}).catch(()=>{});
  }
  $("importRefresh").onclick=load;
  $("importHtml").onclick=async()=>{
    if(busy)return;
    const current=++generation;
    setBusy(true,"run"); result.hidden=true; progress.hidden=false;
    progress.querySelector("progress").removeAttribute("value");
    stage.textContent=(globalThis.RootedI18n?.t('import.chooseABookmarksHtmlFileYouCan') ?? "Выберите файл HTML-закладок; чтение и импорт можно отменить");
    try{
      const d=await R.json("importBookmarksHtml",{}, {timeout:600000});
      if(current!==generation)return;
      showReport(d); setBusy(false);
    }catch(e){if(current===generation)unknown(e)}
  };
  function transferDialog(cookies){
    if(busy)return;
    const dialog=document.createElement("dialog"); dialog.className="rooted-transfer-dialog";
    const form=document.createElement("form"), title=document.createElement("h2"), note=document.createElement("p");
    title.textContent=cookies?(globalThis.RootedI18n?.t('import.importEncryptedCookies') ?? "Импорт зашифрованных cookies"):(globalThis.RootedI18n?.t('import.importPasswordsFromACsv') ?? "Импорт паролей из CSV");
    note.textContent=cookies?(globalThis.RootedI18n?.t('import.cookiesCanGrantAccessToAccountsUse') ?? "Cookies могут открыть доступ к аккаунтам. Выберите только свой файл, созданный расширением ROOTED. Существующие cookies с тем же именем, доменом и путём могут быть заменены."):(globalThis.RootedI18n?.t('import.thisCsvContainsUnencryptedPasswordsOnlyUse') ?? "CSV содержит открытые пароли. Импортируйте только свой штатный экспорт браузера; затем удалите CSV. Существующие пароли не перезаписываются.");
    const label=document.createElement("label"), consent=document.createElement("input");consent.type="checkbox";consent.required=true;
    label.append(consent,document.createTextNode((globalThis.RootedI18n?.t('import.iAgreeToTransferThisDataTo') ?? " Разрешаю перенос этих данных в мой локальный профиль ROOTED.")));
    const pass=document.createElement("input"); pass.type="password";pass.autocomplete="off";pass.maxLength=1024;pass.required=cookies;pass.hidden=!cookies;
    pass.placeholder=(globalThis.RootedI18n?.t('import.transferFilePasswordNotYourWindowsPassword') ?? "Пароль файла переноса (не пароль Windows)");pass.setAttribute("aria-label",(globalThis.RootedI18n?.t('import.encryptedTransferFilePassword') ?? "Пароль зашифрованного файла переноса"));
    const actions=document.createElement("div"), yes=document.createElement("button"), no=document.createElement("button");actions.className="p7-toolbar";
    yes.type="submit";yes.className="button primary";yes.textContent=(globalThis.RootedI18n?.t('import.chooseAFileAndImport') ?? "Выбрать файл и импортировать");
    no.type="button";no.className="button";no.textContent=(globalThis.RootedI18n?.t('common.cancel') ?? "Отмена");no.onclick=()=>dialog.close();actions.append(no,yes);
    form.append(title,note,label,pass,actions);dialog.append(form);document.body.append(dialog);
    dialog.addEventListener("close",()=>{pass.value="";dialog.remove()});
    form.addEventListener("submit",async event=>{
      event.preventDefault();if(!event.isTrusted || !form.reportValidity() || busy)return;
      if(typeof window.cefQuery!=="function"){pass.value="";dialog.close();message(globalThis.RootedI18n?.t("import.browserOnly") ?? "Импорт доступен только внутри ROOTED.");return;}
      const fields={cmd:cookies?"importCookieTransfer":"importPasswordsCsv",consent:true,passphrase:cookies?pass.value:""};
      pass.value="";dialog.close(); const current=++generation;
      setBusy(true,"run");result.hidden=true;progress.hidden=false;progress.querySelector("progress").removeAttribute("value");
      stage.textContent=(globalThis.RootedI18n?.t('import.chooseAFileWaitUntilTheBrowser') ?? "Выберите файл. Дождитесь чтения, импорта и сохранения cookies.");
      try{
        // Private native request: do not route a transfer password through preview,
        // modules, logging wrappers or any generic automation interface.
        const pending=new Promise((resolve,reject)=>window.cefQuery({request:JSON.stringify(fields),persistent:false,
          onSuccess:value=>{try{resolve(JSON.parse(value||"{}"))}catch(_){reject(new Error((globalThis.RootedI18n?.t('import.theBrowserReturnedAnInvalidImportResponse') ?? "Браузер вернул некорректный ответ на запрос импорта.")))}},
          onFailure:(_,message)=>reject(new Error(message||(globalThis.RootedI18n?.t('import.importFailed') ?? "Ошибка импорта.")))}));
        fields.passphrase="";
        const response=await pending;if(current!==generation)return;showReport(response);setBusy(false);
      }catch(error){if(current===generation)unknown(error)}finally{fields.passphrase=""}
    });
    dialog.showModal();consent.focus();
  }
  $("importCookieTransfer")?.addEventListener("click",event=>{if(event.isTrusted)transferDialog(true)});
  $("importPasswordsCsv")?.addEventListener("click",event=>{if(event.isTrusted)transferDialog(false)});
  $("importStart").onclick=async()=>{
    if(busy)return;
    const profiles=Object.freeze([...document.querySelectorAll(".import-profile:checked")].map(x=>x.dataset.id));
    const types=Object.freeze([...document.querySelectorAll("[data-import-type]:checked")].map(x=>x.dataset.importType));
    if(!types.length)return R.toast((globalThis.RootedI18n?.t('import.chooseAtLeastOneDataType') ?? "Выберите хотя бы один тип данных."));
    if(!profiles.length)return R.toast((globalThis.RootedI18n?.t('import.chooseAtLeastOneProfile') ?? "Выберите хотя бы один профиль."));
    const current=++generation;
    setBusy(true,"run"); result.hidden=true; progress.hidden=false;
    progress.querySelector("progress").removeAttribute("value");
    stage.textContent=(globalThis.RootedI18n?.t('import.readingSourcesTransferringRecordsAndWaitingFor') ?? "Читаем источники, переносим записи и ждём сохранения cookies.");
    try{
      const d=await R.json("importRun",{profiles,types}, {timeout:600000});
      if(current!==generation)return;
      showReport(d); setBusy(false);
    }catch(e){if(current===generation)unknown(e)}
  };
  cancel.onclick=async()=>{
    if(!busy||operation!=="run"||cancel.disabled)return;
    const current=generation; cancel.disabled=true;
    try{
      const d=await R.json("importCancel",{}, {timeout:10000});
      if(d.cancelRequested!==true)throw new Error(d.error||(globalThis.RootedI18n?.t('import.theBrowserDidnTConfirmCancellation') ?? "Браузер не подтвердил отмену импорта."));
      if(current===generation&&busy)message((globalThis.RootedI18n?.t('import.cancellationRequestedWaitingForPendingSavesEarlier') ?? "Отмена запрошена. Ожидание сохранений cookies и финального сброса; принятые изменения не откатываются."));
    }catch(e){if(current===generation&&busy){unknown(e);cancel.disabled=false}}
  };
  status.onclick=async()=>{
    if(!busy||operation!=="run"||status.disabled)return;
    const current=generation; status.disabled=true;
    try{
      const d=await R.json("importStatus",{}, {timeout:10000});
      if(current!==generation||!busy)return;
      if(d.error||(!d.completed&&!d.phase))throw new Error(d.error||(globalThis.RootedI18n?.t('import.couldnTCheckImportStatus') ?? "Не удалось узнать статус импорта."));
      if(d.completed){showReport(d);++generation;setBusy(false)}
      else message(globalThis.RootedI18n?.t('import.stillRunning',{phase:phases[d.phase]||(globalThis.RootedI18n?.t('import.processingData') ?? "обработка данных"),cookies:count(d.cookies)}) ?? `Импорт продолжается: ${phases[d.phase]||(globalThis.RootedI18n?.t('import.processingData') ?? "обработка данных")}. Пока принято cookies: ${count(d.cookies)}. Это не итоговый результат.`);
    }catch(e){if(current===generation&&busy)unknown(e)}
    finally{if(current===generation)status.disabled=false}
  };
  load();
  // A restored import tab scans while another tab is still active; the native
  // guard rejects that. In windowed CEF switching tabs does not reliably fire
  // visibilitychange, so retry on focus and on becoming visible too.
  const retryScan=()=>{if(!document.hidden&&!busy&&!scanOk)load();};
  document.addEventListener("visibilitychange",retryScan);
  window.addEventListener("focus",retryScan);
}
if(page==="hotkeys"){
  R.sectionActive("hotkeys");
  const table=$("hotkeyTable"),conflict=$("hotkeyConflict"),addCapture=$("hotkeyAddCapture"),addAction=$("hotkeyAddAction");
  let bindings=[],capture=null;
  function combo(e){
    const p=[];
    if(e.ctrlKey)p.push("Ctrl");
    if(e.shiftKey)p.push("Shift");
    if(e.altKey)p.push("Alt");
    let k=e.key;
    if(["Control","Shift","Alt","Meta"].includes(k))return "";
    // CEF hotkeys use Windows virtual keys. In RU the same physical keys
    // still produce Latin VK_A…Z, while Num+ and Num- have separate VKs.
    if(e.code==="NumpadAdd"||(e.location===3&&k==="+"))k="NumpadPlus";
    else if(e.code==="NumpadSubtract"||(e.location===3&&k==="-"))k="NumpadMinus";
    else if(e.code==="Equal")k="Plus"; // Shift distinguishes + from =
    else if(e.code==="Minus")k="Minus";
    else if(/^Key[A-Z]$/.test(e.code))k=e.code.slice(3);
    else if(/^Digit[0-9]$/.test(e.code))k=e.code.slice(5);
    else{
      const map={" ":"Space",ArrowLeft:"Left",ArrowRight:"Right","+":"Plus","=":"Plus","-":"Minus",Add:"NumpadPlus",Subtract:"NumpadMinus"};
      k=map[k]||k;
    }
    if(k.length===1)k=k.toUpperCase();
    p.push(k);return p.join("+");
  }
  function showError(e){conflict.hidden=false;conflict.textContent=e.message||String(e)}
  function cancelCapture(){
    if(!capture)return;
    capture.button.classList.remove("recording");
    capture.button.textContent=capture.label;
    capture=null;
  }
  function captureOn(button,request){
    button.onclick=()=>{
      cancelCapture();
      capture={button,label:button.textContent};
      button.classList.add("recording");button.textContent=(globalThis.RootedI18n?.t('hotkeys.pressAKeyCombination') ?? "Нажмите сочетание…");button.focus();
    };
    button.onblur=()=>{if(capture?.button===button)cancelCapture()};
    button.onkeydown=async e=>{
      if(capture?.button!==button)return;
      e.preventDefault();e.stopPropagation();
      if(e.key==="Escape"){cancelCapture();return;}
      if(e.repeat||e.isComposing||e.keyCode===229)return;
      const keys=combo(e);if(!keys)return;
      // Release before the bridge round trip: repeat keydown must not submit twice.
      cancelCapture();
      try{
        const d=await R.json({...request(),keys});
        bindings=d.bindings||[];conflict.hidden=true;render();
      }catch(err){showError(err)}
    };
  }
  window.addEventListener("blur",cancelCapture);
  // Only built-in labels from the native defaults table. Custom names are data.
  function labelOf(b) {
    const key = "hotkeys.builtin." + (b.id || b.action);
    return !b.custom && globalThis.RootedI18n?.sourceMatches(key,b.label)
      ? globalThis.RootedI18n.t(key) : b.label;
  }
  window.addEventListener("rooted-locale", render);
  function populateActions(){
    const seen=new Set(),current=addAction.value;
    addAction.replaceChildren();
    for(const b of bindings){
      if(seen.has(b.action)||b.custom)continue;
      seen.add(b.action);
      const o=document.createElement("option");
      o.value=b.action;o.textContent=labelOf(b).replace(/ · .*/,"");addAction.append(o);
    }
    if([...addAction.options].some(o=>o.value===current))addAction.value=current;
  }
  function render(){
    cancelCapture();populateActions();
    const q=$("hotkeySearch").value.toLocaleLowerCase("ru-RU");
    table.replaceChildren();
    for(const b of bindings.filter(x=>(labelOf(x)+" "+x.keys).toLocaleLowerCase("ru-RU").includes(q))){
      const row=document.createElement("div");row.className="hotkey-row";
      const label=document.createElement("div");
      label.innerHTML=`<strong>${esc(labelOf(b))}</strong><br><small>${b.custom?(globalThis.RootedI18n?.t('hotkeys.customShortcut') ?? "Пользовательское сочетание"):esc(b.action)}</small>`;
      const key=document.createElement("button");
      key.className="hotkey-capture";key.textContent=b.keys;
      captureOn(key,()=>({cmd:"hotkeysRebind",action:b.id||b.action}));
      const reset=document.createElement("button");
      reset.className="quiet-button";reset.textContent=(globalThis.RootedI18n?.t('common.reset') ?? "Сбросить");reset.hidden=!!b.custom;
      reset.onclick=async()=>{
        try{const d=await R.json({cmd:"hotkeysReset",action:b.id||b.action});bindings=d.bindings||[];render()}catch(e){showError(e)}
      };
      const remove=document.createElement("button");
      remove.className="quiet-button danger";remove.textContent=b.enabled?(globalThis.RootedI18n?.t('common.delete') ?? "Удалить"):(globalThis.RootedI18n?.t('hotkeys.restore') ?? "Вернуть");
      remove.onclick=async()=>{
        try{
          const d=await R.json(b.enabled?{cmd:"hotkeysRemove",action:b.id||b.action}:{cmd:"hotkeysReset",action:b.id||b.action});
          bindings=d.bindings||[];render();
        }catch(e){showError(e)}
      };
      key.disabled=!b.enabled;row.classList.toggle("is-disabled",!b.enabled);
      row.append(label,key,reset,remove);table.append(row);
    }
  }
  async function load(){const d=await R.json({cmd:"hotkeysList"});bindings=d.bindings||[];render()}
  captureOn(addCapture,()=>({cmd:"hotkeysAdd",action:addAction.value}));
  $("hotkeySearch").oninput=render;
  $("hotkeyResetAll").onclick=async()=>{
    const d=await R.json({cmd:"hotkeysReset",action:""});bindings=d.bindings||[];render();R.toast((globalThis.RootedI18n?.t('hotkeys.resetDone') ?? "Горячие клавиши сброшены."));
  };
  load();
}
if(page==="settings"){const collision=$("downloadCollision"),ask=$("downloadAsk"),mode=$("logoMode"),fg=$("logoForeground"),bg=$("logoBackground"),colorRow=$("logoColorRow");const set=(k,v)=>R.query({cmd:"setSetting",k,v});const visibility=()=>{if(colorRow)colorRow.hidden=mode.value!=="custom"};R.json({cmd:"settingsData"}).then(x=>{collision.value=x.downloadCollision||"rename";ask.setAttribute("aria-checked",String(x.downloadAsk==="1"));mode.value=x.logoMode||"theme";fg.value=x.logoForeground||"#b6e9c7";bg.value=x.logoBackground||"#131916";visibility()});collision.onchange=()=>set("downloadCollision",collision.value);mode.onchange=async()=>{await set("logoMode",mode.value);visibility()};ask.onclick=async()=>{const n=ask.getAttribute("aria-checked")!=="true";await set("downloadAsk",n?"1":"0");ask.setAttribute("aria-checked",String(n))};fg.oninput=()=>set("logoForeground",fg.value);bg.oninput=()=>set("logoBackground",bg.value);const codecSwitch=$("codecCompat"),codecSites=$("codecSites"),codecText=$("codecCompatText"),codecAuto=$("codecAuto"),codecExclude=$("codecExclude");if(codecSwitch&&codecSites){const codecDefault=codecSites.placeholder;const codecModeRows=()=>{const auto=!codecAuto||codecAuto.getAttribute("aria-checked")==="true",sitesRow=$("codecSitesRow"),excludeRow=$("codecExcludeRow");if(sitesRow)sitesRow.hidden=auto;if(excludeRow)excludeRow.hidden=!auto};R.json({cmd:"settingsData"}).then(x=>{const gpuSwitch=$("codecGpu");if(gpuSwitch)gpuSwitch.setAttribute("aria-checked",String(x.codecGpu!=="0"));if(!x.codecAvailable){codecSwitch.disabled=codecSites.disabled=true;if(gpuSwitch)gpuSwitch.disabled=true;if(codecAuto)codecAuto.disabled=true;if(codecExclude)codecExclude.disabled=true;codecText.textContent=(globalThis.RootedI18n?.t('settings.thisBuildDoesnTIncludeRootedCodec') ?? "В этой сборке нет rooted_codec_host — H.264/AAC недоступны");return}codecSwitch.setAttribute("aria-checked",String(x.codecCompat!=="0"));codecSites.value=x.codecSites||codecDefault;if(codecAuto){codecAuto.setAttribute("aria-checked",String(x.codecAuto!=="0"));codecModeRows()}if(codecExclude)codecExclude.value=x.codecExclude||"";if(x.codecCaps==="none")codecText.textContent=(globalThis.RootedI18n?.t('settings.noSystemDecoder') ?? "Windows не предоставила декодер H.264/AAC (Media Foundation). Установите «Расширения для видео HEVC/H.264» или пакет Media Feature Pack")});codecSwitch.onclick=async()=>{const n=codecSwitch.getAttribute("aria-checked")!=="true";try{await set("codecCompat",n?"1":"0");codecSwitch.setAttribute("aria-checked",String(n))}catch(e){R.toast(e.message)}};{const gpuSwitch=$("codecGpu");if(gpuSwitch)gpuSwitch.onclick=async()=>{const n=gpuSwitch.getAttribute("aria-checked")!=="true";try{await set("codecGpu",n?"1":"0");gpuSwitch.setAttribute("aria-checked",String(n))}catch(e){R.toast(e.message)}}}if(codecAuto)codecAuto.onclick=async()=>{const n=codecAuto.getAttribute("aria-checked")!=="true";try{await set("codecAuto",n?"1":"0");codecAuto.setAttribute("aria-checked",String(n));codecModeRows()}catch(e){R.toast(e.message)}};if(codecExclude)codecExclude.onchange=async()=>{const v=codecExclude.value.toLowerCase().replace(/\s+/g,"").replace(/,+/g,",").replace(/^,|,$/g,"");try{await set("codecExclude",v||"none");const x=await R.json({cmd:"settingsData"});codecExclude.value=x.codecExclude||"";if((x.codecExclude||"")!==v)R.toast((globalThis.RootedI18n?.t('settings.domainListFormat') ?? "Список не сохранён: только домены через запятую"))}catch(e){R.toast(e.message)}};codecSites.onchange=async()=>{const v=codecSites.value.toLowerCase().replace(/\s+/g,"").replace(/,+/g,",").replace(/^,|,$/g,"")||codecDefault;try{await set("codecSites",v);const x=await R.json({cmd:"settingsData"});codecSites.value=x.codecSites||codecDefault;if(x.codecSites!==v)R.toast((globalThis.RootedI18n?.t('settings.domainListFormat') ?? "Список не сохранён: только домены через запятую"))}catch(e){R.toast(e.message)}}}
  // Installer: default browser. Windows only lets the user switch it in
  // «Приложения по умолчанию», so the button opens that page for ROOTED.
  const dbText=$("defaultBrowserText"),dbOpen=$("defaultBrowserOpen");
  const defaultLabels = () => ({default:(globalThis.RootedI18n?.t('settings.rootedIsYourDefaultBrowser') ?? "ROOTED — браузер по умолчанию"),registered:(globalThis.RootedI18n?.t('settings.anotherBrowserIsCurrentlyTheDefaultWindows') ?? "Сейчас основной другой браузер. Windows откроет «Приложения по умолчанию» для ROOTED"),unregistered:(globalThis.RootedI18n?.t('settings.portableBuildInstallRootedToMakeIt') ?? "Портативная сборка: чтобы назначить ROOTED основным, установите его установщиком")});
  const dbLoad=()=>R.json({cmd:"defaultBrowserState"}).then(x=>{const dbLabels=defaultLabels();const st=dbLabels[x.state]?x.state:"unregistered";dbText.textContent=dbLabels[st]+(x.version?(globalThis.RootedI18n?.t('settings.version') ?? " · версия ")+x.version:"");dbOpen.hidden=st==="default";dbOpen.disabled=st==="unregistered"}).catch(()=>{dbText.textContent=(globalThis.RootedI18n?.t('settings.stateUnavailable') ?? "Состояние недоступно");dbOpen.disabled=true});
  if(dbText&&dbOpen){dbLoad();addEventListener("rooted-locale",dbLoad);dbOpen.onclick=async()=>{try{await R.json({cmd:"defaultBrowserOpen"})}catch{}};addEventListener("focus",dbLoad)}}

async function logo(){let mode="static";try{mode=(await R.json({cmd:"settingsData"})).logoMode||"static"}catch{}document.documentElement.classList.remove("logo-dawn","logo-day","logo-sunset","logo-night");if(mode==="timeOfDay"){const h=new Date().getHours();document.documentElement.classList.add(h<7?"logo-night":h<11?"logo-dawn":h<18?"logo-day":h<22?"logo-sunset":"logo-night")}}logo();addEventListener("rooted-native",e=>{if(e.detail?.type==="download")document.documentElement.classList.toggle("logo-loading",["start","progress"].includes(e.detail.state))});
})();
