(() => {
  "use strict";
  const t = (key, fallback, params) => window.RootedI18n?.t(key, params) ?? fallback;
  const R = window.RootedUI;
  const $ = (id) => document.getElementById(id);
  const page = document.body.dataset.page;
  const busy = async (button, task) => {
    if (button?.disabled) return;
    if (button) button.disabled = true;
    try { return await task(); }
    finally { if (button?.isConnected) button.disabled = false; }
  };
  const switchState = (button, value) => {
    if (!button) return;
    button.setAttribute("aria-checked", String(!!value));
    button.classList.toggle("on", !!value);
  };
  const text = (id, value) => { const node = $(id); if (node) node.textContent = String(value ?? "—"); };

  if (page === "automation") {
    R.sectionActive("automation");
    let model = null, token = "", socket = null, authenticated = false, requestId = 10;
    const status = (message, error = false) => {
      R.status($("automationStatus"), message || "");
      $("automationStatus")?.classList.toggle("is-error", error);
    };
    function updateLabels(data, running) {
      text("automationState", running ? t("automation.server.running", "Сервер работает") : data.enabled ? t("automation.server.pending", "Ожидает перезапуска") : t("automation.server.off", "Сервер выключен"));
      text("automationEndpoint", running ? data.endpoint : t("automation.server.disabled", "Выключен"));
      if (data.cdpEnabled && data.cdpPort) text("cdpRuntime", "127.0.0.1:" + data.cdpPort);
      else text("cdpRuntime", data.cdpEnabled ? t("automation.server.restart", "После перезапуска") : t("automation.server.disabled", "Выключен"));
    }
    addEventListener("rooted-locale",()=>{
      if(model) updateLabels(model, !!model.enabled && Number(model.port)>0);
      $("showAutomationExample").textContent=$("automationExample").hidden?t("automation.example.show", "Показать пример"):t("automation.example.hide", "Скрыть пример");
      $("consoleConnect").textContent=socket?t("automation.console.disconnect", "Отключить"):t("automation.console.connect", "Подключить");
    });
    function render(data) {
      model = data;
      const running = !!data.enabled && Number(data.port) > 0;
      $("automationDot").classList.toggle("on", running);
      updateLabels(data, running);
      text("automationClients", Number(data.clients || 0));
      text("automationVersion", "v2");
      $("automationEnabled").disabled = false;
      switchState($("automationEnabled"), !!data.enabled);
      switchState($("externalV2"), !!data.externalV2);
      $("automationPort").value = Number(data.preferredPort || 19377);
      $("cdpPort").value = Number(data.cdpPreferredPort || 9222);
      $("cdpEnabled").disabled = false;
      switchState($("cdpEnabled"), !!data.cdpEnabled);
      $("cdpWarning").hidden = !data.cdpEnabled;
      $("restartAutomation").hidden = !data.restartRequired;
      $("restartNotice").hidden = !data.restartRequired;
      $("consoleConnect").disabled = !running;
    }
    async function load() {
      status(t("automation.loading", "Загрузка…"));
      try { render(await R.json({cmd:"automationGet"})); status(""); }
      catch (error) { status(error.message, true); }
    }
    async function save(patch) {
      if (!model) return;
      const config = {
        revision: model.revision,
        enabled: patch.enabled ?? model.enabled,
        externalV2: patch.externalV2 ?? model.externalV2,
        preferredPort: patch.preferredPort ?? Number($("automationPort").value),
        cdpEnabled: patch.cdpEnabled ?? model.cdpEnabled,
        cdpPreferredPort: patch.cdpPreferredPort ?? Number($("cdpPort").value),
      };
      if (![config.preferredPort, config.cdpPreferredPort].every((n)=>Number.isInteger(n)&&n>=1024&&n<=65535)) {
        R.toast(t("automation.port.invalid", "Порт должен быть целым числом от 1024 до 65535."));render(model);return;
      }
      status(t("automation.saving", "Сохранение…"));
      try { render(await R.json({cmd:"automationSave",config})); status(t("automation.saved", "Сохранено."));setTimeout(()=>status(""),1800); }
      catch (error) { status(error.message,true);await load(); }
    }
    $("automationEnabled").onclick = () => save({enabled:!model?.enabled});
    $("externalV2").onclick=()=>save({externalV2:!model?.externalV2});
    $("automationPort").onchange = () => save({preferredPort:Number($("automationPort").value)});
    $("cdpEnabled").onclick = async () => {
      const next=!model?.cdpEnabled;
      if(next && !(await R.confirm({title:t("automation.devtools.title", "Включить DevTools Protocol?"),text:t("automation.devtools.warning", "CDP даёт полный доступ к вкладкам без токена Automation API. Он будет слушать только 127.0.0.1, но любое локальное приложение сможет подключиться. Требуется перезапуск."),accept:t("automation.devtools.enable", "Включить CDP")})))return;
      save({cdpEnabled:next});
    };
    $("cdpPort").onchange = () => save({cdpPreferredPort:Number($("cdpPort").value)});
    $("revealToken").onclick = () => busy($("revealToken"), async()=>{
      const data=await R.json({cmd:"automationReveal"});token=data.token||"";
      $("tokenValue").value=token;$("tokenValue").type="text";$("hideToken").hidden=false;
    }).catch((error)=>R.toast(error.message));
    $("hideToken").onclick = () => {token="";$("tokenValue").value="•••••••••••••••••••••••••••••••••••••••••••";$("tokenValue").type="password";$("hideToken").hidden=true;};
    $("rotateToken").onclick = () => busy($("rotateToken"),async()=>{
      if(!(await R.confirm({title:t("automation.rotate.title", "Сменить токен?"),text:t("automation.rotate.warning", "Все внешние Automation-подключения будут немедленно отключены. Скриптам понадобится новый токен."),accept:t("automation.rotate.action", "Сменить токен")})))return;
      if(socket)socket.close();const data=await R.json({cmd:"automationRotateToken"});model=data;token=data.token||"";render(data);$("tokenValue").value=token;$("tokenValue").type="text";$("hideToken").hidden=false;R.toast(t("automation.rotate.done", "Токен сменён. Старые подключения закрыты."));
    }).catch((error)=>R.toast(error.message));
    $("restartAutomation").onclick = () => busy($("restartAutomation"),async()=>{
      if(!(await R.confirm({title:t("automation.restart.title", "Перезапустить ROOTED?"),text:t("automation.restart.detail", "Окна браузера закроются, затем ROOTED запустится снова с новыми портами."),accept:t("automation.restart.action", "Перезапустить")})))return;
      await R.query({cmd:"automationRestart"});
    }).catch((error)=>R.toast(error.message));
    const log = (direction, payload) => {
      const line=document.createElement("div");line.textContent=`${new Date().toLocaleTimeString()} ${direction} ${typeof payload==="string"?payload:JSON.stringify(payload,null,2)}`;
      $("consoleLog").append(line);$("consoleLog").scrollTop=$("consoleLog").scrollHeight;
    };
    const disconnect = () => {
      socket=null;authenticated=false;$("consoleConnect").textContent=t("automation.console.connect", "Подключить");$("consoleSend").disabled=true;
    };
    $("consoleConnect").onclick = () => busy($("consoleConnect"),async()=>{
      if(socket){socket.close();return;}
      if(!token){const data=await R.json({cmd:"automationReveal"});token=data.token||"";}
      if(!token||!model?.endpoint)throw new Error(t("automation.console.missing", "Нет токена или endpoint."));
      log("·",t("automation.console.connecting", "Подключение к ")+model.endpoint);
      socket=new WebSocket(model.endpoint);authenticated=false;$("consoleSend").disabled=true;
      socket.onopen=()=>{log("·",t("automation.console.open", "WebSocket открыт; проверяю токен"));socket.send(JSON.stringify({jsonrpc:"2.0",id:1,method:"auth",params:{token}}));$("consoleConnect").textContent=t("automation.console.disconnect", "Отключить");};
      socket.onmessage=(event)=>{let payload=event.data;try{payload=JSON.parse(payload);}catch(_){}log("←",payload);if(payload&&payload.id===1){if(payload.result&&payload.result.authenticated===true){authenticated=true;$("consoleSend").disabled=false;log("·",t("automation.console.accepted", "Аутентификация успешна"));}else{log("!",t("automation.console.rejected", "Аутентификация отклонена"));socket?.close(1008,"auth failed");}}};
      socket.onerror=()=>log("!",t("automation.console.failed", "Ошибка WebSocket"));
      socket.onclose=(event)=>{log("·",t("automation.console.closed", `Соединение закрыто (${event.code}${event.reason?": "+event.reason:""})`, {code:event.code, reason:event.reason ? ": " + event.reason : ""}));disconnect();};
    }).catch((error)=>{disconnect();R.toast(error.message);});
    $("consoleForm").onsubmit=(event)=>{
      event.preventDefault();if(!socket||socket.readyState!==WebSocket.OPEN||!authenticated)return;
      const method=$("consoleMethod").value.trim();if(!method)return;
      let params={};try{params=JSON.parse($("consoleParams").value||"{}");if(!params||Array.isArray(params)||typeof params!=="object")throw 0;}catch(_){R.toast(t("automation.console.invalid", "Параметры должны быть JSON-объектом."));return;}
      const request={jsonrpc:"2.0",id:requestId++,method,params};log("→",request);socket.send(JSON.stringify(request));
    };
    $("clearConsole").onclick=()=>$("consoleLog").replaceChildren();
    $("showAutomationExample").onclick=()=>{
      const box=$("automationExample"),show=box.hidden;
      if(show){const endpoint=model?.endpoint||"ws://127.0.0.1:19377",exampleToken=token||"<TOKEN_ИЗ_ROOTED>";box.textContent=`const ws = new WebSocket(${JSON.stringify(endpoint)});\nws.addEventListener("open", () => {\n  ws.send(JSON.stringify({jsonrpc:"2.0",id:1,method:"auth",params:{token:${JSON.stringify(exampleToken)}}}));\n});\nws.addEventListener("message", event => console.log(JSON.parse(event.data)));`;}
      box.hidden=!show;$("showAutomationExample").textContent=show?t("automation.example.hide", "Скрыть пример"):t("automation.example.show", "Показать пример");
    };
    R.json({cmd:"automationCatalog"}).then((catalog)=>{
      const container=$("methodList");container.replaceChildren();let group="";
      for(const item of catalog.methods||[]){const next=item.name.split(".")[0];if(next!==group){group=next;const heading=document.createElement("div");heading.className="p6-method-group";heading.textContent=group;container.append(heading);}const row=document.createElement("button");row.type="button";row.className="p6-method";const code=document.createElement("code"),summary=document.createElement("p");code.textContent=item.name;summary.textContent=item.summary||"";row.append(code,summary);row.onclick=()=>{$("consoleMethod").value=item.name;$("consoleParams").value=JSON.stringify(item.requestExample?.params||{},null,2);};container.append(row);}
      const methods=(catalog.methods||[]).length, events=(catalog.events||[]).length;
      const updateCount=()=>text("catalogCount",
        t("automation.catalog.methods",methods+" методов",{count:methods})+" · "+
        t("automation.catalog.events",events+" событий",{count:events}));
      updateCount(); addEventListener("rooted-locale", updateCount);
    }).catch((error)=>text("catalogCount",error.message));
    addEventListener("beforeunload",()=>{if(socket)socket.close();token="";});
    load();
  }

  if (page === "modules") {
    R.sectionActive("modules");
    let snapshot=null,working=false;
    const statusLabels=()=>({enabled:t("modules.state.running", "Работает"),disabled:t("modules.state.disabled", "Выключен"),crashed:t("modules.state.crashed", "Сбой"),timeout:t("modules.state.timeout", "Тайм-аут"),"manifest-error":t("modules.state.manifest", "Ошибка manifest"),"min-api":t("modules.state.upgrade", "Модуль требует более новую версию ROOTED — обновите браузер")});
    function make(tag, className, value){const node=document.createElement(tag);if(className)node.className=className;if(value!==undefined)node.textContent=value;return node;}
    async function command(payload,button){
      if(working)return;working=true;
      try{snapshot=await busy(button,()=>R.json(payload));render(snapshot);}
      catch(error){R.toast(error.message);if(snapshot)render(snapshot);}
      finally{working=false;}
    }
    function settingControl(module,item){
      const row=make("div","module-setting"),label=make("label"),name=make("span","",item.label||item.key),note=make("small","",item.description||item.key),value=Object.prototype.hasOwnProperty.call(module.values||{},item.key)?module.values[item.key]:item.default;
      label.append(name,note);let control;
      if(item.type==="bool"){control=document.createElement("input");control.type="checkbox";control.checked=!!value;}
      else if(item.type==="select"){control=document.createElement("select");control.className="p6-field";for(const option of item.options||[]){const node=document.createElement("option");node.value=String(option);node.textContent=String(option);control.append(node);}control.value=String(value??"");}
      else{control=document.createElement("input");control.className="p6-field";control.type=item.type==="number"?"number":item.type==="color"?"color":"text";control.value=value??"";}
      control.setAttribute("aria-label",item.label||item.key);control.onchange=async()=>{const next=item.type==="bool"?control.checked:item.type==="number"?Number(control.value):control.value;control.disabled=true;try{await R.query({cmd:"moduleSettingSet",id:module.id,key:item.key,value:next});module.values=module.values||{};module.values[item.key]=next;R.toast(t("modules.saved", "Настройка сохранена."));}catch(error){R.toast(error.message);}finally{control.disabled=false;}};
      row.append(label,control);return row;
    }
    // Discard the previous bindings on each render. Only first-party labels
    // are rebound: module descriptions, logs and edited controls are not.
    let labels = [], states = statusLabels();
    addEventListener("rooted-locale", () => {
      states = statusLabels();
      for (const refresh of labels) refresh();
    });
    function render(data){
      labels=[];
      snapshot=data;text("moduleCount",(data.modules||[]).length);text("moduleApi","v"+(data.apiVersion||1));
      $("hostDot").classList.toggle("on",!!data.hostRunning);$("hostDotSmall").classList.toggle("on",!!data.hostRunning);labels.push(()=>{text("hostState",data.hostRunning?t("modules.host.running", "Модули выполняются в отдельном изолированном процессе"):t("modules.host.off", "Хост не запущен"));});
      const grid=$("moduleGrid");grid.replaceChildren();
      if(!(data.modules||[]).length){const empty=make("div","p6-empty");const title=make("strong"),copy=make("span");empty.append(title,copy);grid.append(empty);
        labels.push(()=>{title.textContent=t("modules.empty.title", "Модулей пока нет");copy.textContent=t("modules.empty.detail", "Добавьте папку с manifest.json или одиночный .js и нажмите «Пересканировать».");});}
      for(const module of data.modules||[]){
        const card=make("article","module-card"+(module.error?" is-error":""));
        const head=make("header","module-card-head"),glyph=make("div","module-glyph",String(module.name||module.id||"M").slice(0,1).toUpperCase()),title=make("div","module-title"),h3=make("h3","",module.name||module.id),sub=make("p","",`${module.id} · ${module.version||"0.0.0"}`),state=make("small","module-state "+(module.status==="enabled"?"on":module.error?"error":"")),toggle=document.createElement("button");title.append(h3,sub,state);toggle.type="button";toggle.className="switch module-switch";toggle.setAttribute("role","switch");toggle.setAttribute("aria-checked",String(!!module.enabled));labels.push(()=>{
          toggle.setAttribute("aria-label",(module.enabled?t("modules.action.disableNamed", "Выключить "):t("modules.action.enableNamed", "Включить "))+(module.name||module.id));toggle.title=!module.valid?t("modules.action.damaged", "Модуль повреждён — включение недоступно"):!module.compatible?t("modules.action.incompatible", "Несовместимая версия Module API"):module.enabled?t("modules.action.disable", "Выключить модуль"):t("modules.action.enable", "Включить модуль");
          state.textContent=states[module.status]||module.status||"—";
        });toggle.append(make("span","switch-track"));toggle.disabled=!module.valid||!module.compatible;toggle.onclick=()=>{toggle.setAttribute("aria-checked",String(!module.enabled));command({cmd:module.enabled?"moduleDisable":"moduleEnable",id:module.id},toggle);};head.append(glyph,title,toggle);
        const body=make("div","module-body"),description=make("p","module-description",module.manifest?.description),meta=make("div","module-meta");
        for(const permission of module.manifest?.permissions||[])meta.append(make("span","p6-chip",permission));
        if(module.badge) {
          const badge = make("span","p6-chip on");
          labels.push(() => { badge.textContent = t("modules.badge","Значок: " + module.badge,{badge:module.badge}); });
          meta.append(badge);
        }
        body.append(description,meta);
        if(!module.manifest?.description) labels.push(()=>{description.textContent=t("modules.local", "Локальный модуль ROOTED.");});
        if((module.manifest?.permissions||[]).includes("memory")){const danger=make("label","module-memory-grant"),box=document.createElement("input"),copy=make("span");box.type="checkbox";box.checked=!!module.grantMemory;box.onchange=async()=>{const wanted=box.checked;box.disabled=true;try{snapshot=await R.json({cmd:"moduleGrantMemory",id:module.id,grant:wanted});render(snapshot);}catch(error){box.checked=!wanted;R.toast(error.message);}finally{box.disabled=false;}};labels.push(()=>{copy.textContent=t("modules.memory.warning", "Разрешить модулю доступ к памяти браузера — небезопасно, включайте только для доверенных модулей");});danger.append(box,copy);body.append(danger);}
        if(module.error)body.append(make("p","module-error",module.error));
        const actions=make("footer","module-actions"),remove=make("button","quiet-button module-remove");labels.push(()=>{remove.textContent=t("modules.action.delete", "Удалить");});remove.type="button";remove.onclick=async()=>{if(await R.confirm({title:t("modules.delete.title", "Удалить модуль?"),text:t("modules.delete.detail", `${module.name||module.id} будет перемещён в корзину.`, {name:module.name||module.id}),accept:t("modules.action.delete", "Удалить")}))command({cmd:"moduleDelete",id:module.id},remove);};actions.append(remove);
        const specs=module.manifest?.settings||[];if(specs.length){const details=make("details","module-settings"),summary=make("summary");labels.push(()=>{summary.textContent=t("modules.settings.header", `Настройки · ${specs.length}`, {count:specs.length});});details.append(summary);for(const item of specs)details.append(settingControl(module,item));body.append(details);}
        card.append(head,body,actions);grid.append(card);
      }
      if (data.logTail) $("moduleLog").textContent = data.logTail;
      else labels.push(() => { $("moduleLog").textContent = t("modules.log.empty", "Лог пока пуст."); });
      for(const refresh of labels) refresh();
    }
    async function load(){R.status($("modulesStatus"),t("modules.loading", "Загрузка…"));try{render(await R.json({cmd:"modulesList"}));R.status($("modulesStatus"),"");}catch(error){R.status($("modulesStatus"),error.message);}}
    $("rescanModules").onclick=()=>command({cmd:"modulesRescan"},$("rescanModules"));
    $("openModulesFolder").onclick=()=>R.query({cmd:"modulesOpenFolder"}).catch((error)=>R.toast(error.message));
    $("openModuleLog").onclick=()=>R.query({cmd:"modulesOpenLog"}).catch((error)=>R.toast(error.message));
    $("refreshModules").onclick=load;
    load();
  }

  if (page === "settings") {
    const root=$("moduleSettingsRoot"),container=$("settingsModuleSections");
    const make=(tag,className,value)=>{const node=document.createElement(tag);if(className)node.className=className;if(value!==undefined)node.textContent=value;return node;};
    function control(module,item){
      const row=make("div","module-setting"),label=make("label"),title=make("span","",item.label||item.key),hint=make("small","",item.description||item.key),current=Object.prototype.hasOwnProperty.call(module.values||{},item.key)?module.values[item.key]:item.default;
      label.append(title,hint);let input;
      if(item.type==="bool"){input=document.createElement("input");input.type="checkbox";input.checked=!!current;}
      else if(item.type==="select"){input=document.createElement("select");input.className="p6-field";for(const option of item.options||[]){const entry=document.createElement("option");entry.value=String(option);entry.textContent=String(option);input.append(entry);}input.value=String(current??"");}
      else{input=document.createElement("input");input.className="p6-field";input.type=item.type==="number"?"number":item.type==="color"?"color":"text";input.value=current??"";}
      input.setAttribute("aria-label",`${module.name||module.id}: ${item.label||item.key}`);
      input.onchange=async()=>{const next=item.type==="bool"?input.checked:item.type==="number"?Number(input.value):input.value;input.disabled=true;try{await R.query({cmd:"moduleSettingSet",id:module.id,key:item.key,value:next});module.values=module.values||{};module.values[item.key]=next;R.toast(t("settings.modules.saved", "Настройка модуля сохранена."));}catch(error){R.toast(error.message);}finally{input.disabled=false;}};
      row.append(label,input);return row;
    }
    R.json({cmd:"modulesList"}).then((data)=>{
      const labels=[];
      container.replaceChildren();let count=0;
      for(const module of data.modules||[]){const specs=module.manifest?.settings||[];if(!module.valid||!specs.length)continue;count++;
        const panel=make("section","panel settings-module-card"),head=make("header","settings-module-head"),name=make("strong","",module.name||module.id),meta=make("small","",`${module.id} · ${module.enabled?t("settings.modules.on", "включён"):t("settings.modules.off", "выключен")}`),controls=make("div","settings-module-controls");labels.push(()=>{meta.textContent=`${module.id} · ${module.enabled?t("settings.modules.on", "включён"):t("settings.modules.off", "выключен")}`;});head.append(name,meta);for(const item of specs)controls.append(control(module,item));panel.append(head,controls);container.append(panel);
      }
      root.hidden=count===0;
      addEventListener("rooted-locale",()=>{for(const refresh of labels)refresh();});
    }).catch((error)=>{root.hidden=false;container.replaceChildren(make("p","p6-note",t("settings.modules.failed", `Не удалось загрузить настройки модулей: ${error.message}`, {error:error.message})));});
  }
})();
