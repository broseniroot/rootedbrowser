(() => {
  'use strict';
  // Secrets never enter preview RPC, localStorage, custom events or logs.
  function rpc(cmd, fields = {}) {
    return new Promise((resolve, reject) => {
      if (typeof window.cefQuery !== 'function') {
        reject(new Error((globalThis.RootedI18n?.t('password-manager.openRootedPasswordsInRootedThisPage') ?? "Откройте rooted://passwords внутри ROOTED. На этой странице нет подключения к локальному хранилищу. Повторный ввод пароля не поможет.")));
        return;
      }
      window.cefQuery({request: JSON.stringify({cmd, ...fields}), persistent: false,
        onSuccess(value) { try { resolve(JSON.parse(value || '{}')); } catch (_) { reject(new Error((globalThis.RootedI18n?.t('password-manager.invalidResponseFromStorage') ?? "Некорректный ответ хранилища."))); } },
        onFailure(code, message) { const error = new Error(message || (globalThis.RootedI18n?.t('password-manager.couldnTCompleteTheAction') ?? "Не удалось выполнить действие.")); error.code = code; reject(error); }});
    });
  }
  function el(tag, cls = '', text) {
    const node = document.createElement(tag); node.className = cls;
    if (text !== undefined) node.textContent = text;
    return node;
  }
  function button(text, handler, cls = '') {
    const node = el('button', cls, text); node.type = 'button';
    node.addEventListener('click', event => { if (event.isTrusted) handler(event); });
    return node;
  }
  function mount(root) {
    if (!root || root.dataset.passwordManagerMounted) return;
    root.dataset.passwordManagerMounted = 'true'; root.classList.add('password-manager');
    const title = el('header', 'pm-header');
    const copy = el('div'); copy.append(el('h1', '', (globalThis.RootedI18n?.t('password-manager.title') ?? "Пароли")), el('p', 'pm-muted', (globalThis.RootedI18n?.t('password-manager.description') ?? "Сохраняются после входа на сайт. Для просмотра подтвердите свою учётную запись Windows.")));
    title.append(copy);
    const toolbar = el('div', 'pm-toolbar');
    const search = el('input', 'pm-search'); search.type = 'search'; search.placeholder = (globalThis.RootedI18n?.t('password-manager.findASite') ?? "Найти сайт");
    search.setAttribute('aria-label', (globalThis.RootedI18n?.t('password-manager.searchSavedSites') ?? "Поиск сохранённых сайтов")); search.autocomplete = 'off'; search.maxLength = 4096;
    const refresh = button((globalThis.RootedI18n?.t('password-manager.refresh') ?? "Обновить"), () => load()); toolbar.append(search, refresh);
    const status = el('p', 'pm-status'); status.setAttribute('role', 'status'); status.setAttribute('aria-live', 'polite');
    const list = el('div', 'pm-list');
    const note = el('p', 'pm-help pm-muted', (globalThis.RootedI18n?.t('password-manager.autofillHelp') ?? 'На HTTPS-сайте нажмите на поле логина или пароля и выберите аккаунт мышью или клавишами ↑/↓ и Enter. Дополнительно доступны кнопка на панели и ПКМ → «Автозаполнение паролей». На первом шаге входа заполняется только логин; форму ROOTED не отправляет.'));
    root.replaceChildren(title, toolbar, status, list, note);
    let sites = [], generation = 0, lockTimer = 0, session = '', busy = false, unlocking = false;
    const hidden = new Set();
    function tell(text, error = false) { status.textContent = text; status.classList.toggle('pm-error', error); }
    function hideSecrets() { for (const hide of [...hidden]) hide(); }
    function lock(render = true) {
      ++generation; clearTimeout(lockTimer); hideSecrets();
      for (const dialog of root.querySelectorAll('dialog')) { dialog.close(); dialog.remove(); }
      const wasOpen = !!session || unlocking; session = ''; busy = false; unlocking = false;
      refresh.disabled = false; search.disabled = false;
      if (wasOpen) rpc('passwordLock').catch(() => {});
      list.replaceChildren();
      if (render) { renderSites(); tell((globalThis.RootedI18n?.t('password-manager.passwordsHidden') ?? "Пароли скрыты.")); }
    }
    window.addEventListener('blur', () => { if (session) lock(); });
    window.addEventListener('pagehide', () => lock(false));
    document.addEventListener('visibilitychange', () => { if (document.visibilityState !== 'visible') lock(); });
    function renderSites() {
      list.replaceChildren();
      const query = search.value.trim().toLocaleLowerCase();
      const rows = sites.filter(row => row.site.toLocaleLowerCase().includes(query));
      for (const row of rows) {
        const choose = button('', () => openSite(row), 'pm-site');
        const label = el('span', 'pm-site-name', row.site); label.dir = 'auto';
        const count = el('span', 'pm-count', String(row.count));
        count.setAttribute('aria-label', `Сохранённых паролей: ${row.count}`);
        choose.append(el('span', 'pm-site-icon', '◇'), label, count, el('span', 'pm-chevron', '›'));
        choose.disabled = busy; list.append(choose);
      }
      if (!rows.length) list.append(el('p', 'pm-empty', query ? (globalThis.RootedI18n?.t('password-manager.siteNotFound') ?? "Сайт не найден.") : (globalThis.RootedI18n?.t('password-manager.noSavedPasswordsYetWhenYouSign') ?? "Пока нет сохранённых паролей. Войдите на сайт — ROOTED предложит сохранить пароль. Можно также перенести пароли через раздел «Импорт».")));
    }
    async function load() {
      lock(false); const serial = ++generation; tell((globalThis.RootedI18n?.t('password-manager.openingLocalStorage') ?? "Открываем локальное хранилище…"));
      try {
        const result = await rpc('passwordSites'); if (serial !== generation) return;
        sites = Array.isArray(result.sites) ? result.sites.filter(row => typeof row.site === 'string' && Number.isInteger(row.count)) : [];
        renderSites(); tell(globalThis.RootedI18n?.t('password-manager.count',{sites:sites.length,passwords:sites.reduce((n,row)=>n+row.count,0)}) ?? `Сайтов: ${sites.length} · Паролей: ${sites.reduce((n, row) => n + row.count, 0)}`);
      } catch (error) { if (serial === generation) { list.replaceChildren(); tell(error.message, true); } }
    }
    search.addEventListener('input', () => { if (session || unlocking) lock(false); renderSites(); });
    async function openSite(site) {
      if (busy) return;
      lock(false); busy = true; unlocking = true; refresh.disabled = true; search.disabled = true; renderSites(); const serial = ++generation;
      tell((globalThis.RootedI18n?.t('password-manager.confirmInTheWindowsDialog') ?? "Подтвердите вход в системном окне Windows…"));
      try {
        const result = await rpc('passwordUnlockSite', {site: site.site, gesture: true});
        if (serial !== generation || document.visibilityState !== 'visible') return;
        session = result.session || '';
        if (!session) throw new Error((globalThis.RootedI18n?.t('password-manager.windowsDeniedAccess') ?? "Windows не предоставила доступ."));
        lockTimer = setTimeout(() => lock(), Math.min(60, Number(result.expiresIn) || 60) * 1000);
        list.replaceChildren();
        const bar = el('div', 'pm-site-header');
        const heading = el('h2', '', site.site); heading.dir = 'auto';
        bar.append(button((globalThis.RootedI18n?.t('password-manager.allSites') ?? "‹ Все сайты"), () => lock()), heading, button((globalThis.RootedI18n?.t('password-manager.lock') ?? "Заблокировать"), () => lock())); list.append(bar);
        for (const meta of result.credentials || []) renderCredential(meta);
        tell((globalThis.RootedI18n?.t('password-manager.accessIsAvailableForOneMinutePasswords') ?? "Доступ открыт на 1 минуту. При уходе со страницы пароли скрываются."));
      } catch (error) { if (serial === generation) tell(error.code === -4 ? (globalThis.RootedI18n?.t('password-manager.verificationCanceled') ?? "Проверка отменена.") : error.message, error.code !== -4); }
      finally { if (serial === generation) { unlocking = false; busy = false; refresh.disabled = false; search.disabled = false; for (const node of list.querySelectorAll('button')) node.disabled = false; } }
    }
    function renderCredential(meta) {
      const card = el('article', 'pm-card');
      const username = el('h3', 'pm-username', meta.username || (globalThis.RootedI18n?.t('password-manager.noUsername') ?? "Без логина")); username.dir = 'auto';
      const secret = el('output', 'pm-secret', '••••••••••••'); secret.setAttribute('aria-label', (globalThis.RootedI18n?.t('password-manager.passwordHidden') ?? "Пароль скрыт"));
      let timer = 0;
      const hide = () => { clearTimeout(timer); secret.textContent = '••••••••••••'; secret.classList.remove('pm-revealed'); reveal.textContent = (globalThis.RootedI18n?.t('password-manager.show') ?? "Показать"); hidden.delete(hide); };
      async function action(cmd) {
        if (busy || !session) return null;
        busy = true; const serial = generation, grant = session;
        for (const node of list.querySelectorAll('button')) node.disabled = true;
        try {
          const response = await rpc(cmd, {id: meta.id, revision: meta.revision, session: grant, gesture: true});
          if (serial !== generation || session !== grant || !card.isConnected) { if (response.password) response.password = ''; return null; }
          return response;
        } catch (error) { if (serial === generation) { if (error.code === -5) lock(); tell(error.code === -4 ? (globalThis.RootedI18n?.t('password-manager.canceled') ?? "Отменено.") : error.message, error.code !== -4); } return null; }
        finally { if (serial === generation) { busy = false; for (const node of list.querySelectorAll('button')) node.disabled = false; } }
      }
      const reveal = button((globalThis.RootedI18n?.t('password-manager.show') ?? "Показать"), async () => {
        if (hidden.has(hide)) { hide(); return; }
        const response = await action('passwordReveal');
        if (!response) return;
        if (document.visibilityState === 'visible' && document.hasFocus()) {
          secret.textContent = response.password || ''; secret.classList.add('pm-revealed'); reveal.textContent = 'Скрыть';
          hidden.add(hide); timer = setTimeout(hide, 20000);
        }
        response.password = '';
      });
      const copy = button((globalThis.RootedI18n?.t('password-manager.copy') ?? "Копировать"), async () => { hideSecrets(); if (await action('passwordCopy')) tell((globalThis.RootedI18n?.t('password-manager.passwordCopiedTheClipboardWillBeCleared') ?? "Пароль скопирован. Неизменённый буфер будет очищен через 30 секунд.")); });
      const remove = button((globalThis.RootedI18n?.t('password-manager.delete') ?? "Удалить"), () => {
        if (busy || !session) return;
        hideSecrets();
        const dialog = el('dialog', 'pm-dialog');
        dialog.append(el('h2', '', 'Удалить этот пароль?'), el('p', 'pm-muted', 'Он исчезнет из активного хранилища. Зашифрованная резервная копия импорта, если она есть, не изменится.'));
        const controls = el('div', 'pm-actions');
        controls.append(button((globalThis.RootedI18n?.t('password-manager.cancel') ?? "Отмена"), () => dialog.close()), button((globalThis.RootedI18n?.t('password-manager.delete') ?? "Удалить"), async () => { dialog.close(); if (await action('passwordRemove')) await load(); }, 'pm-danger'));
        dialog.append(controls); root.append(dialog);
        dialog.addEventListener('close', () => dialog.remove());
        dialog.showModal();
      }, 'pm-danger');
      const actions = el('div', 'pm-actions'); actions.append(reveal, copy, remove);
      card.append(username, secret, actions); list.append(card);
    }
    load();
  }
  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', () => mount(document.querySelector('[data-password-manager]')), {once: true});
  else mount(document.querySelector('[data-password-manager]'));
})();
