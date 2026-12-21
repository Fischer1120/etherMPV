if (!globalThis.mediaHandoff) importScripts('supported.js');
const extension = globalThis.browser ?? globalThis.chrome;
const documentPatterns = [
  '*://bilibili.com/*', '*://*.bilibili.com/*', '*://b23.tv/*', '*://bili2233.cn/*',
  '*://douyu.com/*', '*://*.douyu.com/*', '*://douyutv.com/*', '*://*.douyutv.com/*'
];

function launch(rawUrl) {
  const source = mediaHandoff.normalize(rawUrl);
  const page = new URL(extension.runtime.getURL('launch.html'));
  if (source) page.hash = encodeURIComponent(source);
  extension.tabs.create({url: page.href});
}

extension.runtime.onInstalled.addListener(() => {
  extension.contextMenus.create({
    id: 'mpv-desktop-page',
    title: '用 etherMPV 打开当前页面',
    contexts: ['page'],
    documentUrlPatterns: documentPatterns
  });
  extension.contextMenus.create({
    id: 'mpv-desktop-link',
    title: '用 etherMPV 打开链接',
    contexts: ['link'],
    targetUrlPatterns: documentPatterns
  });
});

extension.action.onClicked.addListener(tab => launch(tab.url));
extension.contextMenus.onClicked.addListener((info, tab) => {
  if (info.menuItemId === 'mpv-desktop-link') launch(info.linkUrl);
  if (info.menuItemId === 'mpv-desktop-page') launch(info.pageUrl || tab?.url);
});
