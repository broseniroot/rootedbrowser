// No native APIs, persistence, external fonts, trackers or background requests.
(() => {
  const update = () => {
    const now = new Date();
    document.querySelectorAll('[data-clock]').forEach(el => el.textContent = now.toLocaleTimeString('ru-RU', {hour:'2-digit', minute:'2-digit'}));
    document.querySelectorAll('[data-date]').forEach(el => el.textContent = now.toLocaleDateString('ru-RU', {weekday:'long', day:'numeric', month:'long'}));
  };
  update();
  let timer;
  const schedule = () => {clearTimeout(timer);if (!document.hidden) {update();timer=setTimeout(schedule,60000-Date.now()%60000);}};
  document.addEventListener('visibilitychange',schedule);schedule();
  document.querySelectorAll('.search').forEach(form => form.addEventListener('submit', event => {
    event.preventDefault();
    const query=form.querySelector('input').value.trim();
    if(query)location.href='https://duckduckgo.com/?q='+encodeURIComponent(query);
  }));
  document.addEventListener('keydown', event => {
    if(event.key==='/'&&!event.ctrlKey&&!event.metaKey&&!event.altKey&&!event.target?.matches?.('input,textarea,[contenteditable]')){
      const input=document.querySelector('.search input');if(input){event.preventDefault();input.focus();}
    }
  });
})();
