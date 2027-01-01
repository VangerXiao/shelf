/* NetEase Cloud Music — Official R1 Shelf Mini-App Demo
 * Custom NetEase Dark Charcoal + Crimson brand theme (non-M3)
 * Features:
 *   - Generous thumb-friendly touch targets for 480x800 handheld screens
 *   - Full-card tap-to-play & dedicated bottom mini-bar tap-to-open-WPS
 *   - In-place spinner feedback on "刷新" & "加载更多歌曲" (preserves scroll!)
 *   - Hot Charts + Cloud Search + QR Code Login + Personal Playlists
 *   - Synced Bilingual Lyrics & Background Playback via shelf.media + WPS
 *   - Cache Registration under Settings > 数据持久化
 */

(function () {
  var ui = shelf.ui;
  var root = ui.root();

  /* Register cover thumbnail cache into Settings > 数据持久化 */
  shelf.persist.registerCache({
    id: "netease_cover_cache",
    title: "网易云封面缓存",
    limitMin: 30,
    limitMax: 500,
    defaultLimit: 150,
    unit: "张",
    note: "缓存网易云歌单与歌曲封面缩略图，加快离线浏览与翻页速度。"
  });

  /* Register desktop widgets (Official Stage C Mini-App Cover Widget Demo) */
  if (shelf.widget && shelf.widget.register) {
    shelf.widget.register({
      id: "daily",
      name: "网易云每日推荐",
      cols: 2,
      rows: 2,
      style: "cover",
      icon: "calendar_month",
      bgColor: "#5A1B27",
      accentColor: "#EC4141",
      title: "每日推荐",
      subtitle: "网易云音乐"
    });
    shelf.widget.register({
      id: "liked",
      name: "我喜欢的音乐",
      cols: 2,
      rows: 2,
      style: "cover",
      icon: "favorite_fill",
      bgColor: "#3D1828",
      accentColor: "#EC4141",
      title: "我喜欢的音乐",
      subtitle: "网易云音乐"
    });
  }

  /* Brand Palette: NetEase Dark Charcoal + Crimson */
  var C = {
    bg: "#121218",
    surface: "#1B1B24",
    surfaceAlt: "#242432",
    surfaceHover: "#2D2D3D",
    border: "#2B2B38",
    red: "#EC4141",
    redSoft: "#381B20",
    text: "#F5F5FA",
    sub: "#9898AA",
    muted: "#707086",
    white: "#FFFFFF"
  };

  var QUICK_CARDS = [
    { key: "daily", label: "每日推荐", sub: "专属30首", icon: "icon:calendar_month", bg: "#421B24", accent: "#EC4141" },
    { key: "3136952023", label: "私人雷达", sub: "懂你口味", icon: "icon:my_location", bg: "#241E46", accent: "#7B68EE" },
    { key: "fm", label: "私人 FM", sub: "随心漫游", icon: "icon:waves", bg: "#173334", accent: "#2BB8A8" },
    { key: "cloud", label: "音乐云盘", sub: "云端曲库", icon: "icon:database", bg: "#1B2A42", accent: "#4E90E8" }
  ];

  var CHARTS = [
    { id: "3778678", name: "热歌榜", kind: "playlist" },
    { id: "19723756", name: "飙升榜", kind: "playlist" },
    { id: "3779629", name: "新歌榜", kind: "playlist" },
    { id: "5320167908", name: "时光雷达", kind: "playlist" },
    { id: "5327906368", name: "乐迷雷达", kind: "playlist" },
    { id: "5362359247", name: "宝藏雷达", kind: "playlist" },
    { id: "5300458264", name: "新歌雷达", kind: "playlist" },
    { id: "newsong", name: "推荐新歌", kind: "newsong" },
    { id: "hotpl", name: "热门歌单", kind: "hotpl" },
    { id: "2884035", name: "原创榜", kind: "playlist" },
    { id: "991319590", name: "说唱榜", kind: "playlist" }
  ];

  function loadSearchHistory() {
    var raw = shelf.storage.get("search_history");
    if (!raw) return [];
    try {
      var arr = JSON.parse(raw);
      return Array.isArray(arr) ? arr.slice(0, 12) : [];
    } catch (e) {
      return [];
    }
  }

  function saveSearchHistory(list) {
    try {
      shelf.storage.set("search_history", JSON.stringify(list.slice(0, 12)));
    } catch (e) {}
  }

  function pushSearchHistory(q) {
    var s = trimStr(q);
    if (!s) return;
    var next = [s];
    for (var i = 0; i < state.searchHistory.length && next.length < 12; i++) {
      if (state.searchHistory[i] !== s) next.push(state.searchHistory[i]);
    }
    state.searchHistory = next;
    saveSearchHistory(next);
  }

  var state = {
    tab: 0,
    cookie: shelf.storage.get("cookie") || "",
    nickname: shelf.storage.get("nickname") || "",
    uid: shelf.storage.get("uid") || "",
    likedPlId: shelf.storage.get("liked_pl_id") || "",
    likedPlName: shelf.storage.get("liked_pl_name") || "我喜欢的音乐",
    quality: shelf.storage.get("quality") || "exhigh",
    apiBase: shelf.storage.get("api_base") || "",
    chartId: CHARTS[0].id,
    chartName: CHARTS[0].name,
    discoverMode: "playlist",
    discoverTracks: [],
    discoverTrackIds: [],
    discoverPlaylists: [],
    discoverLoading: false,
    discoverMoreLoading: false,
    discoverError: "",
    discoverReqSeq: 0,
    searchQuery: "",
    searchHistory: loadSearchHistory(),
    searchTracks: [],
    searchLoading: false,
    searchError: "",
    myPlaylists: [],
    myPlaylistsLoading: false,
    myPlaylistsError: "",
    openLikedAfterFetch: false,
    qrActive: false,
    qrKey: "",
    qrStatus: "",
    qrTimer: 0,
    mediaPlaying: false
  };

  /* ---------------- Helpers ---------------- */

  function trimStr(s) {
    return s ? String(s).replace(/^\s+|\s+$/g, "") : "";
  }

  function cleanApiBase() {
    var b = trimStr(state.apiBase);
    while (b.length > 0 && b.charAt(b.length - 1) === "/") {
      b = b.slice(0, -1);
    }
    return b;
  }

  function fmtDur(ms) {
    var sec = Math.floor((ms || 0) / 1000);
    if (sec <= 0) return "--:--";
    var m = Math.floor(sec / 60);
    var s = sec % 60;
    return (m < 10 ? "0" : "") + m + ":" + (s < 10 ? "0" : "") + s;
  }

  function buildHeaders() {
    var ck = "os=pc; appver=2.9.7";
    if (state.cookie) {
      ck = state.cookie + "; " + ck;
    }
    return {
      "Referer": "https://music.163.com/",
      "Origin": "https://music.163.com",
      "Cookie": ck
    };
  }

  function ncmRequest(directPath, customPath, cb) {
    var base = cleanApiBase();
    var url = base ? (base + customPath) : ("https://music.163.com" + directPath);
    if (base && state.cookie) {
      url += (url.indexOf("?") >= 0 ? "&" : "?") + "cookie=" + encodeURIComponent(state.cookie);
    }
    shelf.http.request({
      method: "GET",
      url: url,
      headers: buildHeaders(),
      timeout: 12000
    }, function (res) {
      if (!res || !res.ok || !res.body) {
        cb(null, res, "网络请求失败");
        return;
      }
      try {
        var data = JSON.parse(res.body);
        cb(data, res, "");
      } catch (e) {
        cb(null, res, "数据解析失败");
      }
    });
  }

  function fmtCount(n) {
    n = Number(n) || 0;
    if (n >= 100000000) return (n / 100000000).toFixed(1) + "亿";
    if (n >= 10000) return (n / 10000).toFixed(1) + "万";
    return String(n);
  }

  function mapTrack(raw, fallbackPic) {
    if (!raw) return null;
    var s = raw.simpleSong || raw.song || raw;
    if (!s || !s.id) return null;
    var artists = [];
    var ar = s.ar || s.artists || [];
    for (var i = 0; i < ar.length; i++) {
      if (ar[i] && ar[i].name) artists.push(ar[i].name);
    }
    if (!artists.length && raw.artist) artists.push(raw.artist);
    var al = s.al || s.album || {};
    var pic = al.picUrl || raw.picUrl || fallbackPic || "";
    if (pic.indexOf("http://") === 0) {
      pic = "https://" + pic.slice(7);
    }
    return {
      id: String(s.id),
      title: s.name || raw.songName || raw.name || "未知曲目",
      artist: artists.length ? artists.join(" / ") : "未知歌手",
      album: al.name || raw.album || "",
      durationMs: s.dt || s.duration || 0,
      coverUrl: pic,
      streamUrl: "netease://" + String(s.id),
      format: state.quality === "lossless" ? "FLAC" : (state.quality === "exhigh" ? "HQ" : "MP3")
    };
  }

  function extractMusicU(cookieHeader) {
    if (!cookieHeader) return "";
    var parts = String(cookieHeader).split(/[;\r\n]+/);
    var musicU = "";
    var csrf = "";
    for (var i = 0; i < parts.length; i++) {
      var p = trimStr(parts[i]);
      if (p.indexOf("MUSIC_U=") === 0 && p.length > 8) {
        musicU = p;
      } else if (p.indexOf("__csrf=") === 0 && p.length > 7) {
        csrf = p;
      }
    }
    var kept = [];
    if (musicU) kept.push(musicU);
    if (csrf) kept.push(csrf);
    return kept.join("; ");
  }

  function hasValidMusicU(ck) {
    return !!(ck && ck.indexOf("MUSIC_U=") >= 0);
  }

  function stopQrPoll() {
    if (state.qrTimer) {
      clearInterval(state.qrTimer);
      state.qrTimer = 0;
    }
  }

  function playTracks(list, index) {
    if (!list || !list.length) return;
    var ok = shelf.media.playQueue(list, index, {
      badge: "网易云",
      badgeColor: C.red,
      cookie: state.cookie,
      apiBase: cleanApiBase(),
      quality: state.quality
    });
    if (ok) {
      ui.toast("正在播放: " + list[index].title, 1500);
      syncMiniPlayer();
    } else {
      ui.toast("播放启动失败", 1800);
    }
  }

  /* ---------------- Root Frame ---------------- */

  ui.setStyle(root, {
    bg: C.bg,
    flex: "column",
    padTop: 40,
    padBottom: 18
  });

  /* Top Brand Bar */
  var header = ui.box(root, {
    w: "full",
    h: 62,
    padX: 16,
    flex: "row",
    justify: "between",
    alignItems: "center"
  });

  var brandLeft = ui.box(header, {
    w: "auto",
    h: "auto",
    flex: "row",
    alignItems: "center",
    gap: 10
  });

  var discBadge = ui.box(brandLeft, {
    w: 38,
    h: 38,
    radius: 19,
    bg: C.red,
    flex: "row",
    justify: "center",
    alignItems: "center"
  });
  ui.image(discBadge, {
    src: "icon:music_note",
    w: 22,
    h: 22,
    tint: C.white
  });

  ui.label(brandLeft, {
    text: "网易云音乐",
    fontSize: 24,
    color: C.text
  });

  var accountPill = ui.button(header, {
    h: 40,
    radius: 20,
    bg: C.surfaceAlt,
    color: C.text,
    fontSize: 16,
    padX: 16,
    padY: 6,
    text: state.nickname ? state.nickname : "扫码登录",
    onClick: function () {
      switchTab(2);
    }
  });

  /* Main Body Container */
  var body = ui.box(root, {
    w: "full",
    grow: 1,
    flex: "column",
    clip: true
  });

  /* Persistent Mini-Player Bar (shown when shelf.media is active)
   * Left/Middle zone opens full-screen Shelf WPS; Right buttons are separate
   * generous touch targets for Play/Pause and Next. */
  var miniBar = ui.box(root, {
    w: "full",
    h: 74,
    bg: "#1F1D28",
    borderW: 1,
    borderColor: "#332F42",
    padX: 12,
    flex: "row",
    alignItems: "center",
    gap: 10,
    hidden: true
  });

  var miniOpenZone = ui.box(miniBar, {
    grow: 1,
    h: "full",
    flex: "row",
    alignItems: "center",
    gap: 12,
    onClick: function () {
      shelf.media.openWps();
    }
  });

  var miniDisc = ui.box(miniOpenZone, {
    w: 46,
    h: 46,
    radius: 23,
    bg: C.red,
    flex: "row",
    justify: "center",
    alignItems: "center"
  });
  ui.image(miniDisc, {
    src: "icon:album",
    w: 24,
    h: 24,
    tint: C.white
  });

  var miniMeta = ui.box(miniOpenZone, {
    grow: 1,
    h: "auto",
    flex: "column",
    gap: 3
  });
  var miniTitle = ui.label(miniMeta, {
    w: "full",
    text: "未播放",
    fontSize: 18,
    color: C.text,
    mode: "dots"
  });
  var miniSub = ui.label(miniMeta, {
    w: "full",
    text: "点击进入正在播放",
    fontSize: 14,
    color: C.sub,
    mode: "dots"
  });

  var miniPlayBtn = ui.box(miniBar, {
    w: 48,
    h: 48,
    radius: 24,
    bg: C.red,
    flex: "row",
    justify: "center",
    alignItems: "center",
    onClick: function () {
      shelf.media.toggle();
      setTimeout(syncMiniPlayer, 120);
    }
  });
  var miniPlayIcon = ui.image(miniPlayBtn, {
    src: "icon:play_arrow_fill",
    w: 24,
    h: 24,
    tint: C.white
  });

  var miniNextBtn = ui.box(miniBar, {
    w: 46,
    h: 46,
    radius: 23,
    bg: C.surfaceHover,
    flex: "row",
    justify: "center",
    alignItems: "center",
    onClick: function () {
      shelf.media.next();
      setTimeout(syncMiniPlayer, 180);
    }
  });
  ui.image(miniNextBtn, {
    src: "icon:skip_next_fill",
    w: 24,
    h: 24,
    tint: C.text
  });

  /* Bottom Navigation Bar */
  var navBar = ui.box(root, {
    w: "full",
    h: 62,
    bg: "#16161F",
    borderW: 1,
    borderColor: "#262634",
    flex: "row",
    justify: "around",
    alignItems: "center"
  });

  var NAV_ITEMS = [
    { label: "发现", icon: "icon:explore" },
    { label: "搜索", icon: "icon:search" },
    { label: "我的", icon: "icon:library_music" }
  ];
  var navRefs = [];

  for (var ni = 0; ni < NAV_ITEMS.length; ni++) {
    (function (idx) {
      var item = ui.box(navBar, {
        w: 138,
        h: 50,
        radius: 16,
        flex: "row",
        justify: "center",
        alignItems: "center",
        gap: 8,
        onClick: function () {
          switchTab(idx);
        }
      });
      var ico = ui.image(item, {
        src: NAV_ITEMS[idx].icon,
        w: 22,
        h: 22,
        tint: idx === 0 ? C.red : C.sub
      });
      var lbl = ui.label(item, {
        text: NAV_ITEMS[idx].label,
        fontSize: 18,
        color: idx === 0 ? C.red : C.sub
      });
      navRefs.push({ box: item, ico: ico, lbl: lbl });
    })(ni);
  }

  function refreshNavHighlight() {
    for (var i = 0; i < navRefs.length; i++) {
      var active = (i === state.tab);
      ui.setStyle(navRefs[i].box, {
        bg: active ? C.redSoft : "#16161F",
        bgOpa: active ? 255 : 0
      });
      ui.setStyle(navRefs[i].lbl, { color: active ? C.red : C.sub });
      ui.setStyle(navRefs[i].ico, { tint: active ? C.red : C.sub, opa: active ? 255 : 190 });
    }
    ui.setText(accountPill, state.nickname ? state.nickname : "扫码登录");
  }

  /* ---------------- Shared Track Card Builder ---------------- */

  function appendTrackCard(container, tracks, idx, showRank) {
    var tr = tracks[idx];
    var card = ui.box(container, {
      w: "full",
      h: 82,
      bg: C.surface,
      radius: 16,
      padX: 12,
      flex: "row",
      alignItems: "center",
      gap: 12,
      onClick: function () {
        playTracks(tracks, idx);
      }
    });

    if (showRank) {
      ui.label(card, {
        w: 28,
        text: String(idx + 1),
        fontSize: 18,
        color: idx < 3 ? C.red : C.muted,
        align: "center"
      });
    }

    ui.image(card, {
      w: 58,
      h: 58,
      radius: 12,
      src: tr.coverUrl,
      thumbSize: 64
    });

    var meta = ui.box(card, {
      grow: 1,
      h: "auto",
      flex: "column",
      gap: 4
    });
    ui.label(meta, {
      w: "full",
      text: tr.title,
      fontSize: 18,
      color: C.text,
      mode: "dots"
    });
    var subText = tr.artist + (tr.album ? (" · " + tr.album) : "");
    ui.label(meta, {
      w: "full",
      text: subText,
      fontSize: 14,
      color: C.sub,
      mode: "dots"
    });

    ui.label(card, {
      w: 48,
      text: fmtDur(tr.durationMs),
      fontSize: 14,
      color: C.muted,
      align: "right"
    });
  }

  function renderTrackRows(container, tracks, showRank) {
    ui.clear(container);
    if (!tracks || !tracks.length) {
      var empty = ui.box(container, {
        w: "full",
        h: 160,
        flex: "column",
        justify: "center",
        alignItems: "center"
      });
      ui.label(empty, {
        text: "暂无曲目",
        fontSize: 18,
        color: C.sub
      });
      return;
    }

    var maxRender = Math.min(tracks.length, 100);
    for (var i = 0; i < maxRender; i++) {
      appendTrackCard(container, tracks, i, showRank);
    }
  }

  /* ---------------- Tab 0: Discover (Quick Cards + Charts + Feeds) ---------------- */

  var discoverQuickRow = -1;
  var discoverQuickRefs = [];
  var discoverPillBar = -1;
  var discoverPillRefs = [];
  var discoverCustomPill = -1;
  var discoverContent = -1;
  var discoverListBox = -1;
  var discoverBannerLbl = -1;
  var discoverMoreWrap = -1;

  function discoverBannerText() {
    if (state.discoverMode === "hotpl") {
      return state.discoverPlaylists.length
        ? (state.chartName + " · " + state.discoverPlaylists.length + " 个歌单")
        : state.chartName;
    }
    if (!state.discoverTracks.length) return state.chartName;
    if (state.discoverTrackIds.length > state.discoverTracks.length) {
      return state.chartName + " · " + state.discoverTracks.length + "/" + state.discoverTrackIds.length + " 首";
    }
    return state.chartName + " · " + state.discoverTracks.length + " 首";
  }

  function updateDiscoverPillStyles() {
    var inQuick = false;
    for (var q = 0; q < discoverQuickRefs.length; q++) {
      var qref = discoverQuickRefs[q];
      var qact = (qref.key === state.chartId);
      if (qact) inQuick = true;
      ui.setStyle(qref.card, {
        borderW: qact ? 2 : 1,
        borderColor: qact ? qref.accent : C.border
      });
    }
    var inCharts = false;
    for (var i = 0; i < discoverPillRefs.length; i++) {
      var ref = discoverPillRefs[i];
      var active = (ref.id === state.chartId);
      if (active) inCharts = true;
      ui.setStyle(ref.btn, {
        bg: active ? C.red : C.surfaceAlt,
        color: active ? C.white : C.sub
      });
    }
    if (discoverCustomPill >= 0) {
      if (!inCharts && !inQuick && state.chartName) {
        ui.setText(discoverCustomPill, state.chartName);
        ui.setStyle(discoverCustomPill, { hidden: false, bg: C.red, color: C.white });
      } else {
        ui.setStyle(discoverCustomPill, { hidden: true });
      }
    }
  }

  function refreshDiscoverUi() {
    if (state.tab !== 0) return;
    if (discoverContent >= 0) {
      updateDiscoverPillStyles();
      renderDiscoverContent();
    } else {
      renderDiscover();
    }
  }

  function beginDiscoverLoad(key, name, mode) {
    state.chartId = String(key);
    state.chartName = name;
    state.discoverMode = mode;
    state.discoverLoading = true;
    state.discoverMoreLoading = false;
    state.discoverError = "";
    state.discoverTracks = [];
    state.discoverTrackIds = [];
    state.discoverPlaylists = [];
    var seq = ++state.discoverReqSeq;
    refreshDiscoverUi();
    return seq;
  }

  function loadDailySongs() {
    var seq = beginDiscoverLoad("daily", "每日推荐", "daily");
    ncmRequest("/api/v3/discovery/recommend/songs", "/recommend/songs", function (data, res, err) {
      if (seq !== state.discoverReqSeq) return;
      state.discoverLoading = false;
      var raw = (data && data.data && data.data.dailySongs) || (data && data.recommend) || null;
      if (!raw || !raw.length) {
        state.discoverError = err || (data && data.code === 301 ? "请先扫码登录查看每日推荐" : "每日推荐加载失败");
      } else {
        var out = [];
        for (var i = 0; i < raw.length; i++) {
          var t = mapTrack(raw[i]);
          if (t) out.push(t);
        }
        state.discoverTracks = out;
        if (out.length > 0 && shelf.widget && shelf.widget.update) {
          shelf.widget.update("daily", {
            style: "cover",
            title: "每日推荐",
            subtitle: out[0].title + (out[0].artist ? " · " + out[0].artist : ""),
            coverUrl: out[0].coverUrl || ""
          });
        }
      }
      refreshDiscoverUi();
    });
  }

  function loadPersonalFm() {
    var seq = beginDiscoverLoad("fm", "私人 FM", "fm");
    ncmRequest("/api/v1/radio/get?t=" + Date.now(), "/personal_fm?timestamp=" + Date.now(), function (data, res, err) {
      if (seq !== state.discoverReqSeq) return;
      state.discoverLoading = false;
      var raw = data && data.data ? data.data : null;
      if (!raw || !raw.length) {
        state.discoverError = err || "私人 FM 加载失败，请重试";
      } else {
        var out = [];
        for (var i = 0; i < raw.length; i++) {
          var t = mapTrack(raw[i]);
          if (t) out.push(t);
        }
        state.discoverTracks = out;
      }
      refreshDiscoverUi();
    });
  }

  function loadCloudDrive() {
    var seq = beginDiscoverLoad("cloud", "音乐云盘", "cloud");
    if (!hasValidMusicU(state.cookie)) {
      state.discoverLoading = false;
      state.discoverError = "请先前往“我的”扫码登录后访问音乐云盘";
      refreshDiscoverUi();
      return;
    }
    ncmRequest("/api/v1/cloud/get?limit=40&offset=0", "/user/cloud?limit=40&offset=0", function (data, res, err) {
      if (seq !== state.discoverReqSeq) return;
      state.discoverLoading = false;
      var raw = data && data.data ? data.data : null;
      if (!raw) {
        state.discoverError = err || (data && data.code === 301 ? "登录已失效，请重新扫码登录" : "音乐云盘加载失败");
      } else if (!raw.length) {
        state.discoverError = "你的音乐云盘里还没有上传歌曲";
      } else {
        var out = [];
        for (var i = 0; i < raw.length; i++) {
          var t = mapTrack(raw[i]);
          if (t) out.push(t);
        }
        state.discoverTracks = out;
        if (out.length > 0 && shelf.widget && shelf.widget.update) {
          shelf.widget.update("daily", {
            title: "每日推荐",
            subtitle: out[0].title + " 等" + out.length + "首",
            badge: "每日"
          });
        }
      }
      refreshDiscoverUi();
    });
  }

  function loadNewSongs() {
    var seq = beginDiscoverLoad("newsong", "推荐新歌", "newsong");
    ncmRequest("/api/personalized/newsong?limit=25", "/personalized/newsong?limit=25", function (data, res, err) {
      if (seq !== state.discoverReqSeq) return;
      state.discoverLoading = false;
      var raw = data && data.result ? data.result : null;
      if (!raw || !raw.length) {
        state.discoverError = err || "推荐新歌加载失败";
      } else {
        var out = [];
        for (var i = 0; i < raw.length; i++) {
          var t = mapTrack(raw[i], raw[i] ? raw[i].picUrl : "");
          if (t) out.push(t);
        }
        state.discoverTracks = out;
      }
      refreshDiscoverUi();
    });
  }

  function loadHotPlaylists() {
    var seq = beginDiscoverLoad("hotpl", "热门歌单", "hotpl");
    ncmRequest("/api/personalized/playlist?limit=18", "/personalized?limit=18", function (data, res, err) {
      if (seq !== state.discoverReqSeq) return;
      state.discoverLoading = false;
      var raw = data && data.result ? data.result : null;
      if (!raw || !raw.length) {
        state.discoverError = err || "热门歌单加载失败";
      } else {
        state.discoverPlaylists = raw;
      }
      refreshDiscoverUi();
    });
  }

  function loadDiscoverByKey(key, name, kind) {
    if (key === "daily" || kind === "daily") loadDailySongs();
    else if (key === "fm" || kind === "fm") loadPersonalFm();
    else if (key === "cloud" || kind === "cloud") loadCloudDrive();
    else if (key === "newsong" || kind === "newsong") loadNewSongs();
    else if (key === "hotpl" || kind === "hotpl") loadHotPlaylists();
    else loadPlaylist(key, name);
  }

  function retryDiscover() {
    loadDiscoverByKey(state.chartId, state.chartName, state.discoverMode);
  }

  function renderMoreFooter(loading) {
    if (discoverListBox < 0) return;
    if (discoverMoreWrap >= 0) {
      ui.remove(discoverMoreWrap);
      discoverMoreWrap = -1;
    }
    var hasMore = state.discoverMode === "playlist" &&
                  state.discoverTracks.length > 0 &&
                  state.discoverTracks.length < state.discoverTrackIds.length &&
                  state.discoverTracks.length < 100;
    if (!hasMore) return;

    discoverMoreWrap = ui.box(discoverListBox, {
      w: "full",
      h: 64,
      flex: "row",
      justify: "center",
      alignItems: "center",
      gap: 10
    });
    if (loading) {
      ui.spinner(discoverMoreWrap, { size: 32, color: C.red });
      ui.label(discoverMoreWrap, {
        text: "正在加载更多歌曲…",
        fontSize: 16,
        color: C.sub
      });
    } else {
      ui.button(discoverMoreWrap, {
        w: 240,
        h: 46,
        radius: 23,
        bg: C.surfaceAlt,
        borderW: 1,
        borderColor: C.border,
        color: C.text,
        fontSize: 16,
        text: "加载更多歌曲",
        onClick: loadMorePlaylistTracks
      });
    }
  }

  function loadPlaylist(pid, pname) {
    var seq = beginDiscoverLoad(pid, pname, "playlist");

    var direct = "/api/v6/playlist/detail?id=" + encodeURIComponent(pid) + "&n=20&s=0";
    var custom = "/playlist/detail?id=" + encodeURIComponent(pid);
    ncmRequest(direct, custom, function (data, res, err) {
      if (seq !== state.discoverReqSeq) return;
      state.discoverLoading = false;
      if (!data || !data.playlist) {
        state.discoverError = err || "歌单加载失败（请检查网络）";
        state.discoverTracks = [];
        state.discoverTrackIds = [];
      } else {
        var pl = data.playlist;
        if (pl.name) state.chartName = pl.name;
        var raw = pl.tracks || [];
        var out = [];
        for (var i = 0; i < raw.length && out.length < 20; i++) {
          var t = mapTrack(raw[i]);
          if (t) out.push(t);
        }
        state.discoverTracks = out;
        if (String(pid) === String(state.likedPlId) && out.length > 0 && shelf.widget && shelf.widget.update) {
          shelf.widget.update("liked", {
            style: "cover",
            title: "我喜欢的音乐",
            subtitle: out[0].title + (out[0].artist ? " · " + out[0].artist : ""),
            coverUrl: out[0].coverUrl || ""
          });
        }
        var tids = pl.trackIds || [];
        var allIds = [];
        for (var j = 0; j < tids.length && allIds.length < 200; j++) {
          if (tids[j] && tids[j].id) allIds.push(String(tids[j].id));
        }
        state.discoverTrackIds = allIds;
        if (out.length === 0 && allIds.length > 0) {
          refreshDiscoverUi();
          loadMorePlaylistTracks();
          return;
        }
      }
      refreshDiscoverUi();
    });
  }

  function loadMorePlaylistTracks() {
    if (state.discoverMoreLoading) return;
    var start = state.discoverTracks.length;
    if (start >= state.discoverTrackIds.length) return;
    var slice = state.discoverTrackIds.slice(start, start + 20);
    if (!slice.length) return;

    state.discoverMoreLoading = true;
    var seq = state.discoverReqSeq;

    /* Instant in-place spinner replacement without rebuilding or jumping scroll! */
    if (state.tab === 0 && discoverMoreWrap >= 0) {
      ui.clear(discoverMoreWrap);
      ui.spinner(discoverMoreWrap, { size: 32, color: C.red });
      ui.label(discoverMoreWrap, {
        text: "正在加载更多歌曲…",
        fontSize: 16,
        color: C.sub
      });
    }

    var cArr = [];
    for (var i = 0; i < slice.length; i++) {
      cArr.push('{"id":' + slice[i] + "}");
    }
    var direct = "/api/v3/song/detail?c=" + encodeURIComponent("[" + cArr.join(",") + "]");
    var custom = "/song/detail?ids=" + encodeURIComponent(slice.join(","));
    ncmRequest(direct, custom, function (data) {
      if (seq !== state.discoverReqSeq) return;
      state.discoverMoreLoading = false;
      var prevCount = state.discoverTracks.length;
      var raw = data && data.songs ? data.songs : [];
      for (var k = 0; k < raw.length; k++) {
        var t = mapTrack(raw[k]);
        if (t) state.discoverTracks.push(t);
      }
      if (state.tab !== 0) return;

      /* Append newly fetched tracks in-place to preserve scroll position */
      if (discoverListBox >= 0 && prevCount > 0) {
        if (discoverMoreWrap >= 0) {
          ui.remove(discoverMoreWrap);
          discoverMoreWrap = -1;
        }
        for (var m = prevCount; m < state.discoverTracks.length; m++) {
          appendTrackCard(discoverListBox, state.discoverTracks, m, true);
        }
        if (discoverBannerLbl >= 0) ui.setText(discoverBannerLbl, discoverBannerText());
        renderMoreFooter(false);
      } else {
        renderDiscover();
      }
    });
  }

  function renderDiscoverContent() {
    if (discoverContent < 0) {
      renderDiscover();
      return;
    }
    ui.clear(discoverContent);
    discoverListBox = -1;
    discoverBannerLbl = -1;
    discoverMoreWrap = -1;

    /* Playlist Banner Row */
    var banner = ui.box(discoverContent, {
      w: "full",
      h: 52,
      padX: 16,
      flex: "row",
      justify: "between",
      alignItems: "center",
      gap: 8
    });
    discoverBannerLbl = ui.label(banner, {
      grow: 1,
      text: discoverBannerText(),
      fontSize: 16,
      color: C.sub,
      mode: "dots"
    });
    if (state.discoverMode === "fm" && !state.discoverLoading) {
      ui.button(banner, {
        h: 40,
        radius: 20,
        bg: C.surfaceAlt,
        color: C.text,
        fontSize: 15,
        padX: 14,
        padY: 6,
        text: "换一批",
        onClick: loadPersonalFm
      });
    }
    if (state.discoverMode !== "hotpl" && state.discoverTracks.length > 0) {
      ui.button(banner, {
        h: 40,
        radius: 20,
        bg: C.red,
        color: C.white,
        fontSize: 16,
        padX: 18,
        padY: 6,
        text: "全部播放",
        onClick: function () {
          playTracks(state.discoverTracks, 0);
        }
      });
    }

    /* Scrollable Track / Playlist List */
    discoverListBox = ui.box(discoverContent, {
      w: "full",
      grow: 1,
      scroll: true,
      flex: "column",
      padX: 14,
      padBottom: 14,
      gap: 10
    });

    if (state.discoverLoading) {
      var loadBox = ui.box(discoverListBox, {
        w: "full",
        h: 220,
        flex: "column",
        justify: "center",
        alignItems: "center",
        gap: 14
      });
      ui.spinner(loadBox, { size: 42, color: C.red });
      ui.label(loadBox, { text: "正在加载 " + state.chartName + "…", fontSize: 16, color: C.sub });
    } else if (state.discoverError) {
      var errBox = ui.box(discoverListBox, {
        w: "full",
        h: 220,
        flex: "column",
        justify: "center",
        alignItems: "center",
        gap: 14
      });
      ui.label(errBox, { text: state.discoverError, fontSize: 16, color: C.sub, align: "center", mode: "wrap" });
      ui.button(errBox, {
        h: 44,
        radius: 22,
        bg: C.red,
        color: C.white,
        fontSize: 16,
        padX: 28,
        text: state.discoverMode === "cloud" && !hasValidMusicU(state.cookie) ? "前往登录" : "重试",
        onClick: function () {
          if (state.discoverMode === "cloud" && !hasValidMusicU(state.cookie)) {
            switchTab(2);
          } else {
            retryDiscover();
          }
        }
      });
    } else if (state.discoverMode === "hotpl") {
      for (var p = 0; p < state.discoverPlaylists.length; p++) {
        (function (pl) {
          var cov = pl.picUrl || pl.coverImgUrl || "";
          if (cov.indexOf("http://") === 0) cov = "https://" + cov.slice(7);
          var row = ui.box(discoverListBox, {
            w: "full",
            h: 82,
            bg: C.surface,
            radius: 16,
            padX: 12,
            flex: "row",
            alignItems: "center",
            gap: 12,
            onClick: function () {
              loadPlaylist(pl.id, pl.name || "推荐歌单");
            }
          });
          ui.image(row, { w: 58, h: 58, radius: 12, src: cov, thumbSize: 64 });
          var pm = ui.box(row, { grow: 1, h: "auto", flex: "column", gap: 4 });
          ui.label(pm, { w: "full", text: pl.name || "推荐歌单", fontSize: 17, color: C.text, mode: "dots" });
          var subTxt = (pl.trackCount ? (pl.trackCount + " 首  ") : "") +
                       (pl.playCount ? ("播放 " + fmtCount(pl.playCount)) : "");
          ui.label(pm, { w: "full", text: subTxt || "热门精选歌单", fontSize: 14, color: C.sub, mode: "dots" });
          ui.image(row, { src: "icon:chevron_right", w: 22, h: 22, tint: C.muted });
        })(state.discoverPlaylists[p]);
      }
    } else {
      var showRank = (state.discoverMode === "playlist" || state.discoverMode === "daily" || state.discoverMode === "newsong");
      renderTrackRows(discoverListBox, state.discoverTracks, showRank);
      renderMoreFooter(state.discoverMoreLoading);
    }
  }

  function renderDiscover() {
    ui.clear(body);
    discoverQuickRow = -1;
    discoverQuickRefs = [];
    discoverPillBar = -1;
    discoverPillRefs = [];
    discoverCustomPill = -1;
    discoverContent = -1;
    discoverListBox = -1;
    discoverBannerLbl = -1;
    discoverMoreWrap = -1;

    /* Quick Feature Cards Row (每日推荐 / 私人雷达 / 私人 FM / 音乐云盘) */
    discoverQuickRow = ui.box(body, {
      w: "full",
      h: 78,
      padX: 14,
      padY: 4,
      flex: "row",
      alignItems: "center",
      gap: 10,
      scrollX: true
    });

    var hasCurrentInQuick = false;
    for (var qi = 0; qi < QUICK_CARDS.length; qi++) {
      if (QUICK_CARDS[qi].key === state.chartId) hasCurrentInQuick = true;
      (function (qc) {
        var active = (qc.key === state.chartId);
        var card = ui.box(discoverQuickRow, {
          w: 146,
          h: 66,
          radius: 16,
          bg: qc.bg,
          borderW: active ? 2 : 1,
          borderColor: active ? qc.accent : C.border,
          padX: 12,
          flex: "row",
          alignItems: "center",
          gap: 10,
          onClick: function () {
            loadDiscoverByKey(qc.key, qc.label, qc.key === "3136952023" ? "playlist" : qc.key);
          }
        });
        var icoWrap = ui.box(card, {
          w: 38,
          h: 38,
          radius: 12,
          bg: qc.accent,
          flex: "row",
          justify: "center",
          alignItems: "center"
        });
        ui.image(icoWrap, { src: qc.icon, w: 22, h: 22, tint: C.white });
        var txts = ui.box(card, { grow: 1, h: "auto", flex: "column", gap: 2 });
        ui.label(txts, { w: "full", text: qc.label, fontSize: 16, color: C.text, mode: "dots" });
        ui.label(txts, { w: "full", text: qc.sub, fontSize: 12, color: C.sub, mode: "dots" });
        discoverQuickRefs.push({ key: qc.key, card: card, accent: qc.accent });
      })(QUICK_CARDS[qi]);
    }

    /* Persistent Horizontal Chart & Radar Pills (preserves scrollX when switching!) */
    discoverPillBar = ui.box(body, {
      w: "full",
      h: 52,
      padX: 14,
      flex: "row",
      alignItems: "center",
      gap: 10,
      scrollX: true
    });

    var hasCurrentInCharts = false;
    for (var i = 0; i < CHARTS.length; i++) {
      if (CHARTS[i].id === state.chartId) hasCurrentInCharts = true;
      (function (ch) {
        var active = (ch.id === state.chartId);
        var btn = ui.button(discoverPillBar, {
          h: 40,
          radius: 20,
          bg: active ? C.red : C.surfaceAlt,
          color: active ? C.white : C.sub,
          fontSize: 16,
          padX: 16,
          padY: 5,
          text: ch.name,
          onClick: function () {
            loadDiscoverByKey(ch.id, ch.name, ch.kind);
          }
        });
        discoverPillRefs.push({ id: ch.id, btn: btn });
      })(CHARTS[i]);
    }
    discoverCustomPill = ui.button(discoverPillBar, {
      h: 40,
      radius: 20,
      bg: C.red,
      color: C.white,
      fontSize: 16,
      padX: 16,
      padY: 5,
      text: !hasCurrentInCharts && !hasCurrentInQuick && state.chartName ? state.chartName : "",
      hidden: hasCurrentInCharts || hasCurrentInQuick || !state.chartName
    });

    discoverContent = ui.box(body, {
      w: "full",
      grow: 1,
      flex: "column",
      clip: true
    });

    renderDiscoverContent();
  }

  /* ---------------- Tab 1: Search ---------------- */

  var searchInputId = -1;

  function doSearch(keyword) {
    var q = trimStr(keyword !== undefined ? keyword : ui.getText(searchInputId));
    if (!q) {
      ui.toast("请输入关键词", 1400);
      return;
    }
    pushSearchHistory(q);
    state.searchQuery = q;
    state.searchLoading = true;
    state.searchError = "";
    if (state.tab === 1) renderSearch();

    var enc = encodeURIComponent(q);
    var direct = "/api/cloudsearch/pc?s=" + enc + "&type=1&limit=25";
    var custom = "/cloudsearch?keywords=" + enc + "&type=1&limit=25";
    ncmRequest(direct, custom, function (data, res, err) {
      state.searchLoading = false;
      var raw = data && data.result && data.result.songs ? data.result.songs : null;
      if (!raw) {
        state.searchError = err || "未找到相关曲目";
        state.searchTracks = [];
      } else {
        var out = [];
        for (var i = 0; i < raw.length; i++) {
          var t = mapTrack(raw[i]);
          if (t) out.push(t);
        }
        state.searchTracks = out;
      }
      if (state.tab === 1) renderSearch();
    });
  }

  function renderSearch() {
    ui.clear(body);
    discoverPillBar = -1;
    discoverContent = -1;
    discoverListBox = -1;

    var bar = ui.box(body, {
      w: "full",
      h: 64,
      padX: 14,
      padY: 6,
      flex: "row",
      alignItems: "center",
      gap: 10
    });

    searchInputId = ui.input(bar, {
      grow: 1,
      h: 50,
      bg: C.surfaceAlt,
      color: C.text,
      radius: 25,
      placeholder: "搜索歌曲、歌手或专辑",
      text: state.searchQuery,
      onSubmit: function (txt) {
        doSearch(txt);
      }
    });

    ui.button(bar, {
      h: 50,
      radius: 25,
      bg: C.red,
      color: C.white,
      fontSize: 18,
      padX: 22,
      text: "搜索",
      onClick: function () {
        doSearch();
      }
    });

    /* Search History Row */
    var chips = ui.box(body, {
      w: "full",
      h: 48,
      padX: 14,
      flex: "row",
      alignItems: "center",
      gap: 10,
      scrollX: true
    });
    if (state.searchHistory.length > 0) {
      for (var i = 0; i < state.searchHistory.length; i++) {
        (function (kw) {
          ui.button(chips, {
            h: 36,
            radius: 18,
            bg: C.surface,
            borderW: 1,
            borderColor: C.border,
            color: C.sub,
            fontSize: 15,
            padX: 16,
            padY: 4,
            text: kw,
            onClick: function () {
              doSearch(kw);
            }
          });
        })(state.searchHistory[i]);
      }
      ui.button(chips, {
        h: 36,
        radius: 18,
        bg: C.redSoft,
        color: C.red,
        fontSize: 14,
        padX: 14,
        padY: 4,
        text: "清空",
        onClick: function () {
          state.searchHistory = [];
          shelf.storage.remove("search_history");
          renderSearch();
        }
      });
    } else {
      ui.label(chips, {
        text: "暂无历史搜索",
        fontSize: 14,
        color: C.muted
      });
    }

    var listBox = ui.box(body, {
      w: "full",
      grow: 1,
      scroll: true,
      flex: "column",
      padX: 14,
      padTop: 8,
      padBottom: 14,
      gap: 10
    });

    if (state.searchLoading) {
      var ld = ui.box(listBox, {
        w: "full",
        h: 200,
        flex: "column",
        justify: "center",
        alignItems: "center",
        gap: 14
      });
      ui.spinner(ld, { size: 40, color: C.red });
      ui.label(ld, { text: "正在搜索 “" + state.searchQuery + "”…", fontSize: 16, color: C.sub });
    } else if (state.searchError) {
      ui.label(listBox, {
        w: "full",
        padY: 40,
        text: state.searchError,
        fontSize: 18,
        color: C.sub,
        align: "center"
      });
    } else if (state.searchTracks.length > 0) {
      renderTrackRows(listBox, state.searchTracks, false);
    } else {
      ui.label(listBox, {
        w: "full",
        padY: 50,
        text: "输入关键词或点击上方历史记录开始搜索",
        fontSize: 16,
        color: C.muted,
        align: "center"
      });
    }
  }

  /* ---------------- Tab 2: Mine (QR Login + Playlists + Settings) ---------------- */

  var qrStatusLbl = -1;
  var apiInputId = -1;
  var refreshBtnWrap = -1;

  function fetchAccountAndPlaylists() {
    if (!state.cookie || state.myPlaylistsLoading) return;
    if (!hasValidMusicU(state.cookie)) {
      state.myPlaylists = [];
      state.myPlaylistsError = "登录凭证不完整（缺少 MUSIC_U），请退出后重新扫码登录";
      if (state.tab === 2) renderMine();
      return;
    }
    state.myPlaylistsLoading = true;
    state.myPlaylistsError = "";

    /* Instant in-place spinner on the Refresh button without jarring redraw */
    if (state.tab === 2 && refreshBtnWrap >= 0) {
      ui.clear(refreshBtnWrap);
      ui.spinner(refreshBtnWrap, { size: 28, color: C.red });
    }

    ncmRequest("/api/nuser/account/get", "/user/account", function (data, res, err) {
      if (data && data.profile && data.profile.userId) {
        state.uid = String(data.profile.userId);
        state.nickname = data.profile.nickname || ("用户" + state.uid);
        shelf.storage.set("uid", state.uid);
        shelf.storage.set("nickname", state.nickname);
        refreshNavHighlight();
        ncmRequest(
          "/api/user/playlist?uid=" + encodeURIComponent(state.uid) + "&limit=24",
          "/user/playlist?uid=" + encodeURIComponent(state.uid) + "&limit=24",
          function (plData, plRes, plErr) {
            state.myPlaylistsLoading = false;
            if (plData && plData.playlist) {
              state.myPlaylists = plData.playlist;
              state.myPlaylistsError = plData.playlist.length ? "" : "暂无歌单";
              if (plData.playlist.length > 0 && plData.playlist[0].id) {
                var liked = plData.playlist[0];
                state.likedPlId = String(liked.id);
                state.likedPlName = liked.name || "我喜欢的音乐";
                shelf.storage.set("liked_pl_id", state.likedPlId);
                shelf.storage.set("liked_pl_name", state.likedPlName);
                syncCoverWidgetsOnOpen(state.likedPlId, liked.coverImgUrl || "", liked.trackCount || 0);
                if (state.openLikedAfterFetch) {
                  state.openLikedAfterFetch = false;
                  state.tab = 0;
                  refreshNavHighlight();
                  loadPlaylist(state.likedPlId, state.likedPlName);
                  return;
                }
              }
            } else {
              state.myPlaylists = [];
              state.myPlaylistsError = plErr || ("歌单获取失败 (code=" + (plData ? plData.code : "?") + ")");
            }
            state.openLikedAfterFetch = false;
            if (state.tab === 2) renderMine();
          }
        );
      } else {
        state.myPlaylistsLoading = false;
        state.myPlaylists = [];
        state.myPlaylistsError = err || "登录态已失效，请退出后重新扫码登录";
        shelf.log("netease: account/get no profile code=" + (data ? data.code : "null"));
        if (state.tab === 2) renderMine();
      }
    });
  }

  function startQrLogin() {
    stopQrPoll();
    state.qrActive = true;
    state.qrKey = "";
    state.qrStatus = "正在获取登录二维码…";
    if (state.tab === 2) renderMine();

    var ts = Date.now();
    ncmRequest(
      "/api/login/qrcode/unikey?type=1&t=" + ts,
      "/login/qr/key?timestamp=" + ts,
      function (data, res, err) {
        var key = (data && data.unikey) || (data && data.data && data.data.unikey) || "";
        if (!key) {
          state.qrStatus = err || "获取二维码失败，请重试";
          if (state.tab === 2) renderMine();
          return;
        }
        state.qrKey = key;
        state.qrStatus = "请使用手机网易云音乐 App 扫码登录";
        if (state.tab === 2) renderMine();

        state.qrTimer = setInterval(function () {
          if (!state.qrActive || !state.qrKey) {
            stopQrPoll();
            return;
          }
          var t2 = Date.now();
          ncmRequest(
            "/api/login/qrcode/client/login?key=" + encodeURIComponent(state.qrKey) + "&type=1&t=" + t2,
            "/login/qr/check?key=" + encodeURIComponent(state.qrKey) + "&timestamp=" + t2,
            function (st, r2) {
              if (!st) return;
              var code = st.code;
              if (code === 800) {
                state.qrStatus = "二维码已过期，请重新生成";
                stopQrPoll();
                if (qrStatusLbl >= 0) ui.setText(qrStatusLbl, state.qrStatus);
              } else if (code === 801) {
                state.qrStatus = "等待扫码…";
                if (qrStatusLbl >= 0) ui.setText(qrStatusLbl, state.qrStatus);
              } else if (code === 802) {
                state.qrStatus = "已扫码，请在手机端点击确认";
                if (qrStatusLbl >= 0) ui.setText(qrStatusLbl, state.qrStatus);
              } else if (code === 803) {
                stopQrPoll();
                var rawCk = (st.cookie ? String(st.cookie) + "; " : "") + (r2 && r2.cookies ? String(r2.cookies) : "");
                var ck = extractMusicU(rawCk);
                if (hasValidMusicU(ck)) {
                  state.cookie = ck;
                  state.myPlaylistsError = "";
                  shelf.storage.set("cookie", ck);
                  state.qrActive = false;
                  state.qrKey = "";
                  ui.toast("登录成功，正在同步歌单", 2000);
                  fetchAccountAndPlaylists();
                  if (state.tab === 2) renderMine();
                } else {
                  shelf.log("netease: 803 missing MUSIC_U (raw_len=" + rawCk.length + ")");
                  state.qrStatus = "未获取到登录凭证，请重新扫码";
                  if (state.tab === 2) renderMine();
                }
              }
            }
          );
        }, 2500);
      }
    );
  }

  function logout() {
    stopQrPoll();
    state.cookie = "";
    state.nickname = "";
    state.uid = "";
    state.myPlaylists = [];
    state.qrActive = false;
    shelf.storage.remove("cookie");
    shelf.storage.remove("nickname");
    shelf.storage.remove("uid");
    refreshNavHighlight();
    ui.toast("已退出登录", 1500);
    renderMine();
  }

  function renderMine() {
    ui.clear(body);
    discoverPillBar = -1;
    discoverContent = -1;
    discoverListBox = -1;
    qrStatusLbl = -1;
    refreshBtnWrap = -1;

    var sc = ui.box(body, {
      w: "full",
      grow: 1,
      scroll: true,
      flex: "column",
      padX: 16,
      padY: 10,
      gap: 14
    });

    /* Account / QR Card */
    var accCard = ui.box(sc, {
      w: "full",
      h: "auto",
      bg: C.surface,
      radius: 18,
      pad: 18,
      flex: "column",
      gap: 14
    });

    if (state.cookie) {
      var accTop = ui.box(accCard, {
        w: "full",
        h: "auto",
        flex: "row",
        justify: "between",
        alignItems: "center",
        gap: 10
      });
      var accInfo = ui.box(accTop, {
        grow: 1,
        h: "auto",
        flex: "column",
        gap: 4
      });
      ui.label(accInfo, {
        text: state.nickname || "已登录网易云账号",
        fontSize: 22,
        color: C.text
      });
      ui.label(accInfo, {
        text: state.uid ? ("UID: " + state.uid) : "已保存登录凭证",
        fontSize: 14,
        color: C.sub
      });
      ui.button(accTop, {
        h: 42,
        radius: 21,
        bg: C.surfaceHover,
        color: C.text,
        fontSize: 16,
        padX: 18,
        text: "退出",
        onClick: logout
      });
    } else if (state.qrActive) {
      ui.label(accCard, {
        w: "full",
        text: "网易云 App 扫码登录",
        fontSize: 20,
        color: C.text,
        align: "center"
      });

      var qrCenter = ui.box(accCard, {
        w: "full",
        h: "auto",
        flex: "row",
        justify: "center",
        alignItems: "center"
      });

      if (state.qrKey) {
        var qrFrame = ui.box(qrCenter, {
          w: "auto",
          h: "auto",
          bg: C.white,
          radius: 16,
          pad: 14
        });
        ui.qrcode(qrFrame, {
          size: 204,
          darkColor: "#14141A",
          lightColor: "#FFFFFF",
          data: "https://music.163.com/login?codekey=" + state.qrKey
        });
      } else {
        ui.spinner(qrCenter, { size: 44, color: C.red });
      }

      qrStatusLbl = ui.label(accCard, {
        w: "full",
        text: state.qrStatus,
        fontSize: 15,
        color: C.sub,
        align: "center"
      });

      var qrBtns = ui.box(accCard, {
        w: "full",
        h: "auto",
        flex: "row",
        justify: "center",
        gap: 12
      });
      ui.button(qrBtns, {
        h: 44,
        radius: 22,
        bg: C.red,
        color: C.white,
        fontSize: 16,
        padX: 20,
        text: "刷新二维码",
        onClick: startQrLogin
      });
      ui.button(qrBtns, {
        h: 44,
        radius: 22,
        bg: C.surfaceHover,
        color: C.text,
        fontSize: 16,
        padX: 22,
        text: "取消",
        onClick: function () {
          stopQrPoll();
          state.qrActive = false;
          renderMine();
        }
      });
    } else {
      ui.label(accCard, {
        text: "登录网易云音乐",
        fontSize: 22,
        color: C.text
      });
      ui.label(accCard, {
        w: "full",
        text: "支持扫码登录同步个人歌单、红心收藏与高音质权益，凭证仅保存在本地设备。",
        fontSize: 15,
        color: C.sub,
        mode: "wrap"
      });
      ui.button(accCard, {
        w: "full",
        h: 50,
        radius: 25,
        bg: C.red,
        color: C.white,
        fontSize: 18,
        text: "生成扫码登录二维码",
        onClick: startQrLogin
      });
    }

    /* User Playlists (when logged in) */
    if (state.cookie) {
      var plHeader = ui.box(sc, {
        w: "full",
        h: 44,
        flex: "row",
        justify: "between",
        alignItems: "center",
        padX: 4
      });
      ui.label(plHeader, { text: "我的歌单", fontSize: 20, color: C.text });

      refreshBtnWrap = ui.box(plHeader, {
        w: "auto",
        h: 42,
        flex: "row",
        justify: "end",
        alignItems: "center"
      });
      if (state.myPlaylistsLoading) {
        ui.spinner(refreshBtnWrap, { size: 28, color: C.red });
      } else {
        ui.button(refreshBtnWrap, {
          w: "auto",
          h: 38,
          radius: 19,
          bg: C.surfaceAlt,
          color: C.text,
          fontSize: 16,
          padX: 20,
          padY: 4,
          text: "刷新",
          onClick: fetchAccountAndPlaylists
        });
      }

      if (state.myPlaylistsLoading && !state.myPlaylists.length) {
        var plLoad = ui.box(sc, {
          w: "full",
          h: 90,
          flex: "row",
          justify: "center",
          alignItems: "center",
          gap: 10
        });
        ui.spinner(plLoad, { size: 34, color: C.red });
        ui.label(plLoad, { text: "正在同步歌单…", fontSize: 15, color: C.sub });
      } else if (state.myPlaylistsError) {
        ui.label(sc, {
          w: "full",
          padY: 18,
          text: state.myPlaylistsError,
          fontSize: 15,
          color: C.sub,
          align: "center",
          mode: "wrap"
        });
      } else if (state.myPlaylists.length > 0) {
        for (var p = 0; p < Math.min(state.myPlaylists.length, 16); p++) {
          (function (pl) {
            var cov = pl.coverImgUrl || "";
            if (cov.indexOf("http://") === 0) cov = "https://" + cov.slice(7);
            var row = ui.box(sc, {
              w: "full",
              h: 78,
              bg: C.surface,
              radius: 16,
              padX: 12,
              flex: "row",
              alignItems: "center",
              gap: 12,
              onClick: function () {
                state.tab = 0;
                refreshNavHighlight();
                loadPlaylist(pl.id, pl.name || "我的歌单");
              }
            });
            ui.image(row, { w: 56, h: 56, radius: 12, src: cov, thumbSize: 64 });
            var pm = ui.box(row, { grow: 1, h: "auto", flex: "column", gap: 4 });
            ui.label(pm, { w: "full", text: pl.name || "未命名歌单", fontSize: 18, color: C.text, mode: "dots" });
            ui.label(pm, { w: "full", text: (pl.trackCount || 0) + " 首歌曲", fontSize: 14, color: C.sub });
            ui.image(row, { src: "icon:chevron_right", w: 22, h: 22, tint: C.muted });
          })(state.myPlaylists[p]);
        }
      }
    }

    /* Quality Selector Card */
    var qCard = ui.box(sc, {
      w: "full",
      h: "auto",
      bg: C.surface,
      radius: 18,
      pad: 16,
      flex: "column",
      gap: 12
    });
    ui.label(qCard, { text: "流媒体音质偏好", fontSize: 18, color: C.text });
    var qRow = ui.box(qCard, {
      w: "full",
      h: "auto",
      flex: "row",
      gap: 10
    });
    var QUALITIES = [
      { id: "standard", label: "标准 128k" },
      { id: "exhigh", label: "极高 320k" },
      { id: "lossless", label: "无损 FLAC" }
    ];
    for (var qi = 0; qi < QUALITIES.length; qi++) {
      (function (q) {
        var act = (state.quality === q.id);
        ui.button(qRow, {
          grow: 1,
          h: 44,
          radius: 22,
          bg: act ? C.red : C.surfaceAlt,
          color: act ? C.white : C.sub,
          fontSize: 15,
          padX: 6,
          text: q.label,
          onClick: function () {
            state.quality = q.id;
            shelf.storage.set("quality", q.id);
            ui.toast("音质已切换: " + q.label, 1400);
            renderMine();
          }
        });
      })(QUALITIES[qi]);
    }

    /* Custom API Server Card */
    var apiCard = ui.box(sc, {
      w: "full",
      h: "auto",
      bg: C.surface,
      radius: 18,
      pad: 16,
      flex: "column",
      gap: 10
    });
    ui.label(apiCard, { text: "自建 API 地址（可选）", fontSize: 18, color: C.text });
    ui.label(apiCard, {
      w: "full",
      text: "留空时直连网易云官方接口；也可填写自建 NeteaseCloudMusicApi 服务地址。",
      fontSize: 14,
      color: C.sub,
      mode: "wrap"
    });
    var apiRow = ui.box(apiCard, {
      w: "full",
      h: "auto",
      flex: "row",
      alignItems: "center",
      gap: 10
    });
    apiInputId = ui.input(apiRow, {
      grow: 1,
      h: 48,
      bg: C.surfaceAlt,
      color: C.text,
      radius: 16,
      placeholder: "https://api.example.com",
      text: state.apiBase
    });
    ui.button(apiRow, {
      h: 48,
      radius: 16,
      bg: C.red,
      color: C.white,
      fontSize: 16,
      padX: 20,
      text: "保存",
      onClick: function () {
        state.apiBase = trimStr(ui.getText(apiInputId));
        shelf.storage.set("api_base", state.apiBase);
        ui.toast(state.apiBase ? "已保存自定义 API 地址" : "已恢复官方直连模式", 1600);
      }
    });
  }

  /* ---------------- Tab Switching & Mini-Player Sync ---------------- */

  function switchTab(idx) {
    if (idx !== 2) stopQrPoll();
    state.tab = idx;
    refreshNavHighlight();
    if (idx === 0) renderDiscover();
    else if (idx === 1) renderSearch();
    else renderMine();
  }

  function handleLaunchAction() {
    if (!shelf.app || !shelf.app.getLaunchAction) return false;
    var act = shelf.app.getLaunchAction();
    if (!act) return false;
    if (act === "daily") {
      state.tab = 0;
      refreshNavHighlight();
      loadDailySongs();
      return true;
    }
    if (act === "liked") {
      if (!hasValidMusicU(state.cookie)) {
        switchTab(2);
        ui.toast("请先扫码登录查看我喜欢的音乐", 2000);
        return true;
      }
      if (state.likedPlId) {
        state.tab = 0;
        refreshNavHighlight();
        loadPlaylist(state.likedPlId, state.likedPlName || "我喜欢的音乐");
      } else {
        state.openLikedAfterFetch = true;
        switchTab(2);
        fetchAccountAndPlaylists();
      }
      return true;
    }
    return false;
  }

  function syncMiniPlayer() {
    handleLaunchAction();
    var st = shelf.media.getState();
    if (!st || !st.active) {
      ui.setStyle(miniBar, { hidden: true });
      return;
    }
    ui.setStyle(miniBar, { hidden: false });
    ui.setText(miniTitle, st.title || "正在播放");
    var sub = st.artist || "网易云音乐";
    if (st.buffering) sub = "正在缓冲… · " + sub;
    else if (st.paused) sub = "已暂停 · 点击查看歌词与播放页";
    else sub = sub + " · 点击进入播放页";
    ui.setText(miniSub, sub);
    if (st.playing !== state.mediaPlaying) {
      state.mediaPlaying = !!st.playing;
      ui.setSrc(miniPlayIcon, state.mediaPlaying ? "icon:pause_fill" : "icon:play_arrow_fill");
    }
  }

  setInterval(syncMiniPlayer, 700);

  /* Refresh Liked & Daily desktop widget covers ONLY when user manually opens NetEase. */
  var widgetCoversSyncedThisOpen = false;
  function syncCoverWidgetsOnOpen(likedId, fallbackCover, trackCount) {
    if (widgetCoversSyncedThisOpen || !shelf.widget || !shelf.widget.update) return;
    widgetCoversSyncedThisOpen = true;
    if (likedId) {
      ncmRequest(
        "/api/v6/playlist/detail?id=" + encodeURIComponent(likedId) + "&n=1&s=0",
        "/playlist/detail?id=" + encodeURIComponent(likedId),
        function (d) {
          var raw = d && d.playlist && d.playlist.tracks ? d.playlist.tracks : [];
          var first = raw.length > 0 ? mapTrack(raw[0]) : null;
          var pic = (first && first.coverUrl) || fallbackCover || "";
          var sub = first
            ? (first.title + (first.artist ? " · " + first.artist : ""))
            : (trackCount > 0 ? (trackCount + " 首红心歌曲") : "网易云音乐");
          shelf.widget.update("liked", {
            style: "cover",
            title: "我喜欢的音乐",
            subtitle: sub,
            coverUrl: pic
          });
        }
      );
    }
    if (hasValidMusicU(state.cookie)) {
      ncmRequest("/api/v3/discovery/recommend/songs", "/recommend/songs", function (d) {
        var raw = (d && d.data && d.data.dailySongs) || (d && d.recommend) || null;
        if (!raw || !raw.length) return;
        var first = mapTrack(raw[0]);
        if (!first) return;
        shelf.widget.update("daily", {
          style: "cover",
          title: "每日推荐",
          subtitle: first.title + (first.artist ? " · " + first.artist : ""),
          coverUrl: first.coverUrl || ""
        });
      });
    }
  }

  /* Boot */
  refreshNavHighlight();
  var handledBootAction = handleLaunchAction();
  syncMiniPlayer();
  if (state.cookie && !state.myPlaylists.length) {
    fetchAccountAndPlaylists();
  }
  if (!handledBootAction) {
    loadPlaylist(CHARTS[0].id, CHARTS[0].name);
  }
})();
