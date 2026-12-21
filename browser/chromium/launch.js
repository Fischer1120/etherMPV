let source;
try {
  source = mediaHandoff.normalize(decodeURIComponent(window.location.hash.slice(1)));
} catch {
  // A malformed fragment can be left in the address bar by manual editing.
}
if (source) {
  const open = document.getElementById('open');
  const destination = mediaHandoff.handlerUrl(source);
  open.href = destination;
  open.hidden = false;
  document.getElementById('status').textContent = '如果播放器未启动，请点击下方链接。';
  window.location.assign(destination);
}
