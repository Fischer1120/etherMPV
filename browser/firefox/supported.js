globalThis.mediaHandoff = {
  normalize(rawValue) {
    if (!rawValue || rawValue.length > 4096) return null;
    let url;
    try {
      url = new URL(rawValue);
    } catch {
      return null;
    }
    if (!['http:', 'https:'].includes(url.protocol) || url.username || url.password || url.port)
      return null;
    const path = url.pathname;
    const host = url.hostname;

    const biliVideo = ['bilibili.com', 'www.bilibili.com', 'm.bilibili.com'].includes(host)
      && (/^\/(?:video|s\/video|shorts|story)\/(?:BV[A-Za-z0-9]+|av[0-9]+)\/?$/.test(path)
        || /^\/bangumi\/play\/(?:ep|ss)[0-9]+\/?$/.test(path));
    const biliLive = host === 'live.bilibili.com' && /^\/(?:blanc\/)?[0-9]+\/?$/.test(path);
    const shortLink = ['b23.tv', 'bili2233.cn'].includes(host) && path.length > 1;
    const douyu = ['douyu.com', 'www.douyu.com', 'm.douyu.com', 'douyutv.com', 'www.douyutv.com'].includes(host)
      && /^\/(?:[A-Za-z0-9]+|t\/[A-Za-z0-9]+|topic\/[A-Za-z0-9_]+)\/?$/.test(path)
      && !['/directory', '/member', '/download', '/search'].includes(path.replace(/\/$/, ''));

    if (!biliVideo && !biliLive && !shortLink && !douyu) return null;
    url.hash = '';
    return url.href;
  },

  handlerUrl(source) {
    return 'mpvdesktop://open?url=' + encodeURIComponent(source);
  }
};
