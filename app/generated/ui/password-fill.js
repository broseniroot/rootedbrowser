(() => {
  'use strict';
  const button = document.getElementById('passwordfill');
  if (!button) return;
  button.addEventListener('click', event => {
    if (!event.isTrusted || button.disabled || typeof window.cefQuery !== 'function') return;
    button.disabled = true;
    window.cefQuery({
      request: JSON.stringify({cmd: 'passwordPicker', gesture: true}), persistent: false,
      onSuccess(value) {
        button.disabled = false;
        try { if (JSON.parse(value || '{}').filled && typeof toast === 'function') toast('Логин заполнен. Проверьте сайт перед входом.'); } catch (_) {}
      },
      onFailure(code, message) {
        button.disabled = false;
        if (code !== -4 && typeof toast === 'function') toast(message || 'Не удалось заполнить пароль');
      },
    });
  });
})();
