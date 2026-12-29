(() => {
  const pill = document.getElementById('pill');

  window.addEventListener('message', (e) => {
    const d = e.data;
    if (!d || !d.type) return;
    if (d.type === 'theme') {
      if (!d.active) {
        pill.classList.add('hidden');
        return;
      }
      document.getElementById('pName').textContent = d.name || '';
      document.getElementById('pSub').textContent = `${d.item || 'Itens'} ${d.done || 0}/${d.total || 10} · /presente · /neve`;
      pill.classList.remove('hidden');
    } else if (d.type === 'hide') {
      pill.classList.add('hidden');
    }
  });
})();
