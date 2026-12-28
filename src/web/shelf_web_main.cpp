#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "shelf_webview.h"

extern "C" {
#include "shelf.h"
#include "shelf_ime.h"
#include "shelf_icon.h"
#include "shelf_light.h"
#ifndef HOST_PREVIEW
#include "src/drivers/display/fb/lv_linux_fbdev.h"
#include "src/drivers/evdev/lv_evdev.h"
#endif
}

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>

/* ---------------- Globals expected by shelf_ime.c & shelf_icon.c ---------------- */

extern "C" {
lv_font_t * g_font_12;
lv_font_t * g_font_14;
lv_font_t * g_font_18;
lv_font_t * g_font_24;
lv_font_t * g_font_30;
lv_font_t * g_font_40;
lv_font_t * g_font_48;
lv_font_t * g_font_72;
shelf_app_t g_apps[SHELF_MAX_APPS];
int g_app_count;

void shelf_ui_raise_home_bar(void) { }
}

/* Forward declare toast implementation so shelf_ui_toast works */
static void show_toast(const char * text, uint32_t ms);
extern "C" void shelf_ui_toast(const char * text, uint32_t ms)
{
    show_toast(text, ms);
}

/* ---------------- Layout & Theme Constants ---------------- */

#define TOP_BAR_H    76
#define BOT_BAR_H    52
#define VIEW_Y       TOP_BAR_H
#define VIEW_W       SHELF_WEB_VIEW_W
#define VIEW_H       SHELF_WEB_VIEW_H /* 800 - 76 - 52 = 672 */

#define M3_BG        0xFFFFFF
#define M3_BAR_BG    0xF5F1FA
#define M3_CARD_BG   0xFAF8FD
#define M3_TONAL     0xE8DEF8
#define M3_PRIMARY   0x6750A4
#define M3_INDIGO    0x4F378B
#define M3_INK       0x1C1B1F
#define M3_MUTED     0x6E6A75
#define M3_BORDER    0xE4DDF0

static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t) ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static uint32_t lv_tick_cb(void)
{
    return (uint32_t) now_ms();
}

static const char * shelf_root_str(void)
{
    const char * r = getenv("SHELF_ROOT");
    if (r && r[0]) return r;
    if (access("/opt/shelf/assets/fonts/ui.ttf", R_OK) == 0) return "/opt/shelf";
    if (access("./assets/fonts/ui.ttf", R_OK) == 0) return ".";
    return "/opt/shelf";
}

static void shelf_path_local(char * out, size_t sz, const char * rel)
{
    snprintf(out, sz, "%s%s", shelf_root_str(), rel);
}

typedef struct {
    const void * data;
    size_t size;
} mmap_font_buf_t;

static mmap_font_buf_t g_ui_ttf_buf;
static mmap_font_buf_t g_cjk_ttf_buf;

static void load_ttf_once(const char * rel, mmap_font_buf_t * dst)
{
    if (dst->data) return;
    char p[512];
    shelf_path_local(p, sizeof(p), rel);
    int fd = open(p, O_RDONLY);
    if (fd < 0) return;
    struct stat st;
    if (fstat(fd, &st) == 0 && st.st_size > 0) {
        void * m = mmap(NULL, (size_t) st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
        if (m != MAP_FAILED) {
            dst->data = m;
            dst->size = (size_t) st.st_size;
        }
    }
    close(fd);
}

static lv_font_t * load_lv_font(int px)
{
    load_ttf_once("/assets/fonts/ui.ttf", &g_ui_ttf_buf);
    load_ttf_once("/assets/fonts/cjk.ttf", &g_cjk_ttf_buf);
    lv_font_t * f1 = g_ui_ttf_buf.data ? lv_tiny_ttf_create_data(g_ui_ttf_buf.data, g_ui_ttf_buf.size, px) : NULL;
    lv_font_t * f2 = g_cjk_ttf_buf.data ? lv_tiny_ttf_create_data(g_cjk_ttf_buf.data, g_cjk_ttf_buf.size, px) : NULL;
    if (f1 && f2) {
        f1->fallback = f2;
        return f1;
    }
    if (f1) return f1;
    if (f2) return f2;
    return (lv_font_t *) &lv_font_montserrat_14;
}

/* ---------------- App State ---------------- */

static shelf_webview_t * g_wv = NULL;
static bool g_quit_req = false;
static bool g_show_start = true;
static bool g_menu_open = false;

static lv_obj_t * g_top_bar = NULL;
static lv_obj_t * g_url_ta = NULL;
static lv_obj_t * g_reader_pill = NULL;
static lv_obj_t * g_reader_lbl = NULL;
static lv_obj_t * g_reload_btn = NULL;
static lv_obj_t * g_reload_lbl = NULL;
static lv_obj_t * g_prog_bar = NULL;

static lv_obj_t * g_view_img = NULL;
static lv_image_dsc_t g_view_dsc;
static lv_obj_t * g_start_layer = NULL;
static lv_obj_t * g_menu_layer = NULL;
static lv_obj_t * g_menu_mem_lbl = NULL;
static lv_obj_t * g_menu_reader_sw = NULL;
static lv_obj_t * g_menu_js_sw = NULL;
static lv_obj_t * g_zoom_pills[4];

static lv_obj_t * g_bot_bar = NULL;
static lv_obj_t * g_btn_back = NULL;
static lv_obj_t * g_btn_fwd = NULL;
static lv_obj_t * g_btn_js = NULL;
static lv_obj_t * g_btn_js_lbl = NULL;

static lv_obj_t * g_input_bar = NULL;
static lv_obj_t * g_input_ta = NULL;
static lv_obj_t * g_toast_box = NULL;
static lv_obj_t * g_toast_lbl = NULL;
static int64_t g_toast_hide_at = 0;

/* Touch scrolling & inertia */
static bool g_touch_down = false;
static bool g_touch_dragged = false;
static int g_touch_start_x = 0, g_touch_start_y = 0;
static int g_touch_last_x = 0, g_touch_last_y = 0;
static float g_vel_x = 0.0f, g_vel_y = 0.0f;
static int64_t g_last_touch_ms = 0;

static float g_prog_vis = 0.0f;

static lv_obj_t * ui_box(lv_obj_t * parent, int x, int y, int w, int h)
{
    lv_obj_t * o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static void show_toast(const char * text, uint32_t ms)
{
    if (!g_toast_box || !g_toast_lbl || !text) return;
    lv_label_set_text(g_toast_lbl, text);
    lv_obj_clear_flag(g_toast_box, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_toast_box);
    g_toast_hide_at = now_ms() + (int64_t) (ms > 0 ? ms : 2000);
}

static void show_menu_sheet(bool show);
static void show_start_page(bool show);
static void update_chrome_ui(void);

/* ---------------- Built-in Demo HTML Pages ---------------- */

static void open_js_demo_page(void)
{
    static const char * kJsDemoHtml = R"HTML(<!DOCTYPE html>
<html>
<head>
<meta charset="utf-8">
<title>QuickJS 轻应用演示 · Shelf Web</title>
<style>
  body { margin: 0; padding: 16px; background: #FAF8FF; color: #1D1B20; font-size: 15px; }
  .hero { background: #6750A4; color: #FFFFFF; padding: 18px; border-radius: 20px; margin-bottom: 14px; }
  .hero h1 { margin: 0 0 6px 0; font-size: 21px; }
  .hero p { margin: 0; font-size: 13px; color: #EADDFF; }
  .row { display: flex; flex-direction: row; justify-content: space-between; margin-bottom: 12px; }
  .stat { width: 47%; background: #FFFFFF; border: 1px solid #E4DDF0; border-radius: 16px; padding: 12px; }
  .stat .num { font-size: 24px; font-weight: bold; color: #6750A4; margin-bottom: 2px; }
  .stat .cap { font-size: 12px; color: #625B71; }
  .card { background: #FFFFFF; border: 1px solid #E4DDF0; border-radius: 18px; padding: 16px; margin-bottom: 14px; }
  .card h2 { margin: 0 0 8px 0; font-size: 17px; color: #21005D; }
  .btn-row { display: flex; flex-direction: row; margin-top: 10px; }
  .btn { display: inline-block; background: #6750A4; color: #FFFFFF; padding: 10px 18px;
         border-radius: 18px; font-size: 14px; font-weight: bold; margin-right: 10px; }
  .btn-tonal { display: inline-block; background: #EADDFF; color: #21005D; padding: 10px 16px;
               border-radius: 18px; font-size: 14px; font-weight: bold; }
  .pill { display: inline-block; background: #E8DEF8; color: #4F378B; padding: 3px 10px;
          border-radius: 10px; font-size: 12px; margin-right: 6px; margin-bottom: 6px; }
  #log { background: #F3EDF7; border-radius: 12px; padding: 10px 12px; font-size: 13px;
         color: #49454F; margin-top: 10px; line-height: 1.5; }
</style>
</head>
<body>
  <div class="hero">
    <h1>LiteHTML + QuickJS 轻应用容器</h1>
    <p id="env">正在检测运行环境...</p>
  </div>

  <div class="row">
    <div class="stat">
      <div class="num" id="cnt">0</div>
      <div class="cap">交互计数 (localStorage 持久化)</div>
    </div>
    <div class="stat">
      <div class="num" id="mem">--</div>
      <div class="cap">图片缓存占用 (KB)</div>
    </div>
  </div>

  <div class="card">
    <h2>QuickJS 实时 DOM 交互</h2>
    <div>
      <span class="pill">CSS3 Flexbox</span>
      <span class="pill">border-radius</span>
      <span class="pill">ES2023</span>
      <span class="pill">shelf.* 原生桥</span>
    </div>
    <p style="margin:8px 0 4px 0; color:#49454F; line-height:1.5;">
      点击下方按钮测试 QuickJS 事件监听、DOM 局部重排与原生系统提示桥接：
    </p>
    <div class="btn-row">
      <span class="btn" id="btnAdd">+1 计数</span>
      <span class="btn-tonal" id="btnToast">调用原生 Toast</span>
    </div>
    <div id="log">等待交互事件...</div>
  </div>

  <div class="card">
    <h2>开放容器能力</h2>
    <p style="margin:0; color:#49454F; line-height:1.6;">
      所有脚本均在 6 MB 堆上限与 400 ms 单次超时沙箱中执行，既支持未来轻应用/插件界面，又能防止复杂网页脚本拖死 HiBy R1。
    </p>
  </div>

<script>
  var envEl = document.getElementById('env');
  envEl.textContent = shelf.version + ' · 平台: ' + shelf.platform;

  var memEl = document.getElementById('mem');
  memEl.textContent = String(shelf.getMemoryKB());

  var saved = parseInt(localStorage.getItem('demo_count') || '0', 10);
  if (isNaN(saved)) saved = 0;
  var cntEl = document.getElementById('cnt');
  var logEl = document.getElementById('log');
  cntEl.textContent = String(saved);

  document.getElementById('btnAdd').addEventListener('click', function() {
    saved += 1;
    cntEl.textContent = String(saved);
    localStorage.setItem('demo_count', String(saved));
    logEl.textContent = 'QuickJS 已响应点击！当前计数 = ' + saved + '（已写入持久化存储）';
  });

  document.getElementById('btnToast').addEventListener('click', function() {
    shelf.toast('来自 QuickJS 的原生 M3 提示！');
    logEl.textContent = '已调用 window.shelf.toast() 原生桥接口';
  });
</script>
</body>
</html>)HTML";

    show_start_page(false);
    shelf_webview_set_reader_mode(g_wv, false);
    shelf_webview_load_html(g_wv, kJsDemoHtml, "shelf://jsdemo");
    update_chrome_ui();
}

static void open_reader_demo_page(void)
{
    static const char * kReaderDemoHtml = R"HTML(<!DOCTYPE html>
<html>
<head>
<meta charset="utf-8">
<title>在 64MB 内存的 HiBy R1 上构建轻量级 Web 容器</title>
<style>
  body { margin: 0; padding: 0; background: #EFEFEF; color: #222; font-size: 14px; }
  .navbar { background: #1A1A2E; color: #FFF; padding: 10px 12px; font-size: 12px; }
  .navbar a { color: #FFD369; margin-right: 10px; text-decoration: none; }
  .ad-banner { background: #FFEBEE; border: 2px solid #E53935; color: #B71C1C;
               padding: 12px; margin: 10px; font-size: 13px; text-align: center; font-weight: bold; }
  .sidebar { background: #FFF8E1; border: 1px solid #FFE082; padding: 10px; margin: 10px; font-size: 12px; }
  article { background: #FFFFFF; margin: 10px; padding: 16px; border: 1px solid #DDD; line-height: 1.65; }
  article h1 { font-size: 20px; margin: 0 0 10px 0; }
  article h2 { font-size: 17px; margin: 16px 0 8px 0; color: #333; }
  article p { margin: 0 0 10px 0; }
  blockquote { background: #F5F5F5; border-left: 3px solid #999; padding: 8px 12px; margin: 10px 0; }
  footer { background: #263238; color: #B0BEC5; padding: 14px; font-size: 12px; margin-top: 12px; }
</style>
</head>
<body>
  <nav class="navbar">
    <a href="#">首页</a> <a href="#">数码评测</a> <a href="#">音频硬件</a> <a href="#">固件开发</a> <a href="#">登录/注册</a>
  </nav>
  <div class="ad-banner">【推广广告】限时秒杀！超大横幅广告占位区 · 点右上角“阅读”一键净化</div>
  <aside class="sidebar">
    <b>热门排行推荐：</b> 1. 广告链接一 · 2. 广告链接二 · 3. 关注公众号领福利 · 4. 猜你喜欢
  </aside>
  <article class="post-content">
    <h1>在 64MB 内存的 HiBy R1 上构建轻量级 Web 容器</h1>
    <p>对于搭载君正 X1600E 处理器与 64MB 内存的便携 HiFi 播放器而言，传统基于 Chromium 或 WebKit 的完整浏览器内核动辄消耗数百兆内存，几乎不可能稳定运行。</p>
    <h2>为什么选择 LiteHTML + QuickJS？</h2>
    <p>通过将轻量级 C++17 排版引擎 LiteHTML 与仅数百 KB 大小的 QuickJS 脚本引擎组合，我们可以在十几兆内存预算内实现现代 Flexbox 卡片排版、圆角边框与受控的 JavaScript 交互。</p>
    <blockquote>端侧本地阅读模式完全无需云端中转服务器：它使用 Gumbo HTML5 解析器直接对 DOM 树进行正文文本密度打分，剔除导航栏、侧边栏与广告横幅，并以 Material 3 排版风格重新渲染正文。</blockquote>
    <h2>双轨并行的 Shelf 浏览器生态</h2>
    <p>日常查阅维基百科、必应搜索或技术文档时，纯 HTML 极速渲染的 NetSurf 拥有最快的加载速度；而当面对结构化图文文章或未来的轻应用扩展时，Shelf Web 配合一键“本地阅读模式”能提供更舒适的阅读体验与可扩展能力。</p>
    <ul>
      <li>所有解码图片按 480px 屏幕宽度等比缩放，总缓存严格限制在 6 MB 以内。</li>
      <li>QuickJS 沙箱具备 6 MB 堆上限与 400 ms 超时中断保护，杜绝页面脚本卡死系统。</li>
      <li>独立子进程架构确保退出即 100% 释放内存，且后台无损音乐播放全程不中断。</li>
    </ul>
  </article>
  <footer>Copyright 2026 示例门户网站 · 备案号 · 隐私政策 · 友情链接 · 联系客服</footer>
</body>
</html>)HTML";

    show_start_page(false);
    shelf_webview_set_reader_mode(g_wv, false);
    shelf_webview_load_html(g_wv, kReaderDemoHtml, "https://example.org/hiby-r1-web-container");
    update_chrome_ui();
}

/* ---------------- Navigation Helpers ---------------- */

static bool looks_like_url(const char * s)
{
    if (!s || !s[0]) return false;
    if (strncmp(s, "http://", 7) == 0 || strncmp(s, "https://", 8) == 0 ||
        strncmp(s, "file://", 7) == 0 || strncmp(s, "shelf:", 6) == 0) {
        return true;
    }
    if (strchr(s, ' ')) return false;
    const char * dot = strchr(s, '.');
    return dot && dot > s && dot[1] != '\0';
}

static void navigate_input_string(const char * raw)
{
    if (!raw) return;
    while (*raw && isspace((unsigned char) *raw)) raw++;
    if (!*raw) return;

    if (strcmp(raw, "shelf:jsdemo") == 0) { open_js_demo_page(); return; }
    if (strcmp(raw, "shelf:readerdemo") == 0) { open_reader_demo_page(); return; }

    char url[1024];
    if (looks_like_url(raw)) {
        if (strncmp(raw, "http://", 7) == 0 || strncmp(raw, "https://", 8) == 0 ||
            strncmp(raw, "file://", 7) == 0) {
            snprintf(url, sizeof(url), "%s", raw);
        } else {
            snprintf(url, sizeof(url), "https://%s", raw);
        }
    } else {
        /* Bing China returns clean HTML search results without JS captcha */
        char enc[512];
        size_t o = 0;
        static const char hex[] = "0123456789ABCDEF";
        for (const unsigned char * p = (const unsigned char *) raw; *p && o + 4 < sizeof(enc); ++p) {
            if (isalnum(*p) || *p == '-' || *p == '_' || *p == '.') enc[o++] = (char) *p;
            else if (*p == ' ') enc[o++] = '+';
            else {
                enc[o++] = '%';
                enc[o++] = hex[*p >> 4];
                enc[o++] = hex[*p & 0x0F];
            }
        }
        enc[o] = '\0';
        snprintf(url, sizeof(url), "https://cn.bing.com/search?q=%s", enc);
    }

    show_start_page(false);
    show_menu_sheet(false);
    shelf_webview_load_url(g_wv, url);
    update_chrome_ui();
}

/* ---------------- WebView Callbacks ---------------- */

static void on_wv_toast(const char * msg, void *)
{
    show_toast(msg, 2400);
}

static void show_input_bar(bool show, const char * init_val, const char * placeholder, bool is_pwd)
{
    if (!g_input_bar || !g_input_ta) return;
    if (!show) {
        lv_obj_add_flag(g_input_bar, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_textarea_set_password_mode(g_input_ta, is_pwd);
    lv_textarea_set_placeholder_text(g_input_ta, (placeholder && placeholder[0]) ? placeholder : "输入网页表单内容...");
    lv_textarea_set_text(g_input_ta, init_val ? init_val : "");
    lv_obj_clear_flag(g_input_bar, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_input_bar);
    shelf_ime_show(g_input_ta);
}

static void on_wv_input_focus(const char * init_val, const char * placeholder, bool is_pwd, void *)
{
    show_input_bar(true, init_val, placeholder, is_pwd);
}

static void on_wv_state_change(void *)
{
    update_chrome_ui();
}

/* ---------------- UI Refresh Helpers ---------------- */

static void refresh_zoom_pills(void)
{
    static const int zs[4] = { 80, 100, 125, 150 };
    int cur = g_wv ? shelf_webview_get_zoom(g_wv) : 100;
    for (int i = 0; i < 4; i++) {
        if (!g_zoom_pills[i]) continue;
        bool act = (cur == zs[i]);
        lv_obj_set_style_bg_color(g_zoom_pills[i], lv_color_hex(act ? M3_PRIMARY : M3_TONAL), 0);
        lv_obj_t * lbl = lv_obj_get_child(g_zoom_pills[i], 0);
        if (lbl) lv_obj_set_style_text_color(lbl, lv_color_hex(act ? 0xFFFFFF : M3_INK), 0);
    }
}

static void update_chrome_ui(void)
{
    if (!g_wv) return;
    bool loading = shelf_webview_is_loading(g_wv);
    bool reader = shelf_webview_get_reader_mode(g_wv);
    bool rec = shelf_webview_reader_recommended(g_wv);
    bool js_on = shelf_webview_get_js_enabled(g_wv);

    if (g_url_ta && !shelf_ime_is_open()) {
        const char * u = shelf_webview_get_url(g_wv);
        if (g_show_start || !u || !u[0]) {
            lv_textarea_set_text(g_url_ta, "");
        } else {
            lv_textarea_set_text(g_url_ta, u);
        }
    }

    if (g_reader_pill && g_reader_lbl) {
        if (reader) {
            lv_obj_set_style_bg_color(g_reader_pill, lv_color_hex(M3_PRIMARY), 0);
            lv_obj_set_style_border_width(g_reader_pill, 0, 0);
            lv_obj_set_style_text_color(g_reader_lbl, lv_color_hex(0xFFFFFF), 0);
        } else {
            lv_obj_set_style_bg_color(g_reader_pill, lv_color_hex(M3_TONAL), 0);
            lv_obj_set_style_border_width(g_reader_pill, (!g_show_start && rec) ? 2 : 0, 0);
            lv_obj_set_style_border_color(g_reader_pill, lv_color_hex(M3_PRIMARY), 0);
            lv_obj_set_style_text_color(g_reader_lbl, lv_color_hex(M3_INDIGO), 0);
        }
    }

    if (g_reload_lbl) {
        lv_label_set_text(g_reload_lbl, loading ? LV_SYMBOL_CLOSE : LV_SYMBOL_REFRESH);
    }

    if (g_btn_back) {
        lv_obj_set_style_opa(g_btn_back, (!g_show_start && shelf_webview_can_back(g_wv)) ? LV_OPA_COVER : LV_OPA_40, 0);
    }
    if (g_btn_fwd) {
        lv_obj_set_style_opa(g_btn_fwd, (!g_show_start && shelf_webview_can_forward(g_wv)) ? LV_OPA_COVER : LV_OPA_40, 0);
    }
    if (g_btn_js && g_btn_js_lbl) {
        lv_obj_set_style_bg_color(g_btn_js, lv_color_hex(js_on ? M3_TONAL : 0xEAE7EE), 0);
        lv_obj_set_style_text_color(g_btn_js_lbl, lv_color_hex(js_on ? M3_PRIMARY : M3_MUTED), 0);
        lv_label_set_text(g_btn_js_lbl, js_on ? "JS 开" : "JS 关");
    }

    if (g_menu_reader_sw) {
        if (reader) lv_obj_add_state(g_menu_reader_sw, LV_STATE_CHECKED);
        else lv_obj_clear_state(g_menu_reader_sw, LV_STATE_CHECKED);
    }
    if (g_menu_js_sw) {
        if (js_on) lv_obj_add_state(g_menu_js_sw, LV_STATE_CHECKED);
        else lv_obj_clear_state(g_menu_js_sw, LV_STATE_CHECKED);
    }
    if (g_menu_mem_lbl) {
        char buf[96];
        size_t kb = shelf_webview_get_image_cache_bytes(g_wv) / 1024;
        snprintf(buf, sizeof(buf), "图片缓存 %zu KB / 6144 KB · JS 沙箱 6 MB", kb);
        lv_label_set_text(g_menu_mem_lbl, buf);
    }
    refresh_zoom_pills();
}

static void show_start_page(bool show)
{
    g_show_start = show;
    if (g_start_layer) {
        if (show) {
            lv_obj_clear_flag(g_start_layer, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(g_start_layer);
        } else {
            lv_obj_add_flag(g_start_layer, LV_OBJ_FLAG_HIDDEN);
        }
    }
    update_chrome_ui();
}

static void show_menu_sheet(bool show)
{
    g_menu_open = show;
    if (!g_menu_layer) return;
    if (show) {
        update_chrome_ui();
        lv_obj_clear_flag(g_menu_layer, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_menu_layer);
    } else {
        lv_obj_add_flag(g_menu_layer, LV_OBJ_FLAG_HIDDEN);
    }
}

/* ---------------- Event Handlers ---------------- */

static void url_ta_event_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_CLICKED || code == LV_EVENT_FOCUSED) {
        show_menu_sheet(false);
        shelf_ime_show(g_url_ta);
    } else if (code == LV_EVENT_READY) {
        const char * txt = lv_textarea_get_text(g_url_ta);
        shelf_ime_hide();
        navigate_input_string(txt);
    }
}

static void reader_toggle_cb(lv_event_t *)
{
    if (!g_wv) return;
    if (g_show_start) {
        open_reader_demo_page();
        shelf_webview_set_reader_mode(g_wv, true);
        show_toast("已开启本地阅读模式", 1800);
        update_chrome_ui();
        return;
    }
    bool next = !shelf_webview_get_reader_mode(g_wv);
    shelf_webview_set_reader_mode(g_wv, next);
    show_toast(next ? "本地阅读模式：已开启" : "已切回原网页视图", 1800);
    if (g_view_img) lv_obj_invalidate(g_view_img);
    update_chrome_ui();
}

static void reload_btn_cb(lv_event_t *)
{
    if (!g_wv || g_show_start) return;
    if (shelf_webview_is_loading(g_wv)) {
        shelf_webview_stop(g_wv);
    } else {
        shelf_webview_reload(g_wv);
    }
    update_chrome_ui();
}

static void menu_btn_cb(lv_event_t *)
{
    show_menu_sheet(!g_menu_open);
}

static void menu_backdrop_cb(lv_event_t *)
{
    show_menu_sheet(false);
}

static void nav_back_cb(lv_event_t *)
{
    if (!g_wv) return;
    if (!g_show_start && shelf_webview_can_back(g_wv)) {
        shelf_webview_back(g_wv);
    } else if (!g_show_start) {
        show_start_page(true);
    }
    update_chrome_ui();
}

static void nav_fwd_cb(lv_event_t *)
{
    if (g_wv && !g_show_start && shelf_webview_can_forward(g_wv)) {
        shelf_webview_forward(g_wv);
        update_chrome_ui();
    }
}

static void nav_home_cb(lv_event_t *)
{
    show_menu_sheet(false);
    show_start_page(true);
}

static void nav_js_toggle_cb(lv_event_t *)
{
    if (!g_wv) return;
    bool next = !shelf_webview_get_js_enabled(g_wv);
    shelf_webview_set_js_enabled(g_wv, next);
    show_toast(next ? "QuickJS 引擎：已启用" : "QuickJS 引擎：已关闭 (纯排版)", 1800);
    if (g_view_img) lv_obj_invalidate(g_view_img);
    update_chrome_ui();
}

static void nav_exit_cb(lv_event_t *)
{
    g_quit_req = true;
}

static void menu_reader_sw_cb(lv_event_t *)
{
    if (!g_wv || !g_menu_reader_sw) return;
    bool on = lv_obj_has_state(g_menu_reader_sw, LV_STATE_CHECKED);
    shelf_webview_set_reader_mode(g_wv, on);
    if (g_view_img) lv_obj_invalidate(g_view_img);
    update_chrome_ui();
}

static void menu_js_sw_cb(lv_event_t *)
{
    if (!g_wv || !g_menu_js_sw) return;
    bool on = lv_obj_has_state(g_menu_js_sw, LV_STATE_CHECKED);
    shelf_webview_set_js_enabled(g_wv, on);
    if (g_view_img) lv_obj_invalidate(g_view_img);
    update_chrome_ui();
}

static void zoom_btn_cb(lv_event_t * e)
{
    static const int zs[4] = { 80, 100, 125, 150 };
    int idx = (int)(intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx > 3 || !g_wv) return;
    shelf_webview_set_zoom(g_wv, zs[idx]);
    if (g_view_img) lv_obj_invalidate(g_view_img);
    update_chrome_ui();
}

static void input_ready_cb(lv_event_t *)
{
    const char * txt = g_input_ta ? lv_textarea_get_text(g_input_ta) : "";
    shelf_ime_hide();
    show_input_bar(false, "", "", false);
    if (g_wv) {
        shelf_webview_set_input_value(g_wv, txt, true);
        if (g_view_img) lv_obj_invalidate(g_view_img);
    }
}

static void viewport_touch_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (g_show_start || !g_wv) return;

    lv_indev_t * indev = lv_indev_active();
    lv_point_t pt = {0, 0};
    if (indev) lv_indev_get_point(indev, &pt);
    int vx = pt.x;
    int vy = pt.y - VIEW_Y;

    if (code == LV_EVENT_PRESSED) {
        if (shelf_ime_is_open()) {
            shelf_ime_hide();
            show_input_bar(false, "", "", false);
        }
        if (g_menu_open) show_menu_sheet(false);
        g_touch_down = true;
        g_touch_dragged = false;
        g_touch_start_x = g_touch_last_x = vx;
        g_touch_start_y = g_touch_last_y = vy;
        g_vel_x = g_vel_y = 0.0f;
        g_last_touch_ms = now_ms();
    } else if (code == LV_EVENT_PRESSING && g_touch_down) {
        int dx = vx - g_touch_last_x;
        int dy = vy - g_touch_last_y;
        if (!g_touch_dragged && (abs(vx - g_touch_start_x) > 10 || abs(vy - g_touch_start_y) > 10)) {
            g_touch_dragged = true;
        }
        if (g_touch_dragged && (dx != 0 || dy != 0)) {
            shelf_webview_scroll_by(g_wv, -dx, -dy);
            if (g_view_img) lv_obj_invalidate(g_view_img);
            g_vel_x = g_vel_x * 0.5f - (float) dx * 0.5f;
            g_vel_y = g_vel_y * 0.5f - (float) dy * 0.5f;
            g_last_touch_ms = now_ms();
        }
        g_touch_last_x = vx;
        g_touch_last_y = vy;
    } else if (code == LV_EVENT_RELEASED && g_touch_down) {
        g_touch_down = false;
        if (!g_touch_dragged) {
            if (shelf_webview_click(g_wv, vx, vy)) {
                if (g_view_img) lv_obj_invalidate(g_view_img);
                update_chrome_ui();
            }
        } else if (now_ms() - g_last_touch_ms > 90) {
            g_vel_x = g_vel_y = 0.0f;
        }
    }
}

/* ---------------- Start Page Sites ---------------- */

struct quick_site {
    const char * title;
    const char * subtitle;
    const char * url;
    const char * badge;
    uint32_t color;
};

static const quick_site g_quick_sites[] = {
    { "必应搜索", "中文搜索 · HTTPS", "https://cn.bing.com/", "必", 0x008373 },
    { "维基百科", "图文移动百科", "https://zh.m.wikipedia.org/", "维", 0x5B67C9 },
    { "JS 轻应用", "Flexbox + QuickJS", "shelf:jsdemo", "JS", 0x6750A4 },
    { "阅读模式测试", "一键净化复杂网页", "shelf:readerdemo", "阅", 0x9C4D8C },
    { "DuckDuckGo", "轻量无追踪搜索", "https://lite.duckduckgo.com/lite/", "D", 0xD95B38 },
    { "Hacker News", "极客技术资讯", "https://news.ycombinator.com/", "Y", 0xE06D22 },
    { "68k News", "超轻新闻聚合", "http://68k.news/", "68", 0x7A56B8 },
    { "路由器后台", "192.168.1.1", "http://192.168.1.1/", "路", 0x4E8799 },
};
static constexpr int kQuickSiteCount = (int)(sizeof(g_quick_sites) / sizeof(g_quick_sites[0]));

static void quick_site_cb(lv_event_t * e)
{
    int idx = (int)(intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= kQuickSiteCount) return;
    navigate_input_string(g_quick_sites[idx].url);
}

/* ---------------- Build LVGL Material 3 UI ---------------- */

static void build_ui(void)
{
    lv_obj_t * scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(M3_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    /* ---- Top Bar (76px) ---- */
    g_top_bar = ui_box(scr, 0, 0, SHELF_W, TOP_BAR_H);
    lv_obj_set_style_bg_color(g_top_bar, lv_color_hex(M3_BAR_BG), 0);
    lv_obj_set_style_bg_opa(g_top_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(g_top_bar, lv_color_hex(M3_BORDER), 0);
    lv_obj_set_style_border_width(g_top_bar, 1, 0);
    lv_obj_set_style_border_side(g_top_bar, LV_BORDER_SIDE_BOTTOM, 0);

    /* URL pill textarea */
    g_url_ta = lv_textarea_create(g_top_bar);
    lv_obj_set_pos(g_url_ta, 12, 14);
    lv_obj_set_size(g_url_ta, 286, 48);
    lv_textarea_set_one_line(g_url_ta, true);
    lv_textarea_set_placeholder_text(g_url_ta, "输入网址或搜索…");
    lv_obj_set_style_bg_color(g_url_ta, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(g_url_ta, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_url_ta, 24, 0);
    lv_obj_set_style_border_color(g_url_ta, lv_color_hex(M3_BORDER), 0);
    lv_obj_set_style_border_width(g_url_ta, 1, 0);
    lv_obj_set_style_pad_left(g_url_ta, 16, 0);
    lv_obj_set_style_pad_right(g_url_ta, 12, 0);
    lv_obj_set_style_pad_top(g_url_ta, 12, 0);
    lv_obj_set_style_text_font(g_url_ta, g_font_14, 0);
    lv_obj_set_style_text_color(g_url_ta, lv_color_hex(M3_INK), 0);
    lv_obj_set_scrollbar_mode(g_url_ta, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(g_url_ta, url_ta_event_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(g_url_ta, url_ta_event_cb, LV_EVENT_READY, NULL);

    /* Reader Mode Pill ("阅读") */
    g_reader_pill = ui_box(g_top_bar, 306, 16, 62, 44);
    lv_obj_set_style_bg_color(g_reader_pill, lv_color_hex(M3_TONAL), 0);
    lv_obj_set_style_bg_opa(g_reader_pill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_reader_pill, 22, 0);
    lv_obj_add_flag(g_reader_pill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_reader_pill, reader_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_reader_lbl = lv_label_create(g_reader_pill);
    lv_label_set_text(g_reader_lbl, "阅读");
    lv_obj_set_style_text_font(g_reader_lbl, g_font_14, 0);
    lv_obj_set_style_text_color(g_reader_lbl, lv_color_hex(M3_INDIGO), 0);
    lv_obj_center(g_reader_lbl);

    /* Reload / Stop button */
    g_reload_btn = ui_box(g_top_bar, 376, 16, 44, 44);
    lv_obj_set_style_bg_color(g_reload_btn, lv_color_hex(M3_TONAL), 0);
    lv_obj_set_style_bg_opa(g_reload_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_reload_btn, 22, 0);
    lv_obj_add_flag(g_reload_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_reload_btn, reload_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_reload_lbl = lv_label_create(g_reload_btn);
    lv_label_set_text(g_reload_lbl, LV_SYMBOL_REFRESH);
    lv_obj_set_style_text_font(g_reload_lbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(g_reload_lbl, lv_color_hex(M3_INDIGO), 0);
    lv_obj_center(g_reload_lbl);

    /* Menu button */
    lv_obj_t * menu_btn = ui_box(g_top_bar, 426, 16, 44, 44);
    lv_obj_set_style_bg_color(menu_btn, lv_color_hex(M3_TONAL), 0);
    lv_obj_set_style_bg_opa(menu_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(menu_btn, 22, 0);
    lv_obj_add_flag(menu_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(menu_btn, menu_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * mi = shelf_icon_create(menu_btn, "more_vert", 0, 0, 22);
    if (mi) {
        lv_obj_center(mi);
        lv_obj_set_style_image_recolor(mi, lv_color_hex(M3_INDIGO), 0);
        lv_obj_set_style_image_recolor_opa(mi, LV_OPA_COVER, 0);
    }

    /* ---- Progress Bar (4px) ---- */
    g_prog_bar = ui_box(scr, 0, TOP_BAR_H - 4, 0, 4);
    lv_obj_set_style_bg_color(g_prog_bar, lv_color_hex(M3_PRIMARY), 0);
    lv_obj_set_style_bg_opa(g_prog_bar, LV_OPA_COVER, 0);
    lv_obj_add_flag(g_prog_bar, LV_OBJ_FLAG_HIDDEN);

    /* ---- WebView Framebuffer Image ---- */
    memset(&g_view_dsc, 0, sizeof(g_view_dsc));
    g_view_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    g_view_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    g_view_dsc.header.w = VIEW_W;
    g_view_dsc.header.h = VIEW_H;
    g_view_dsc.header.stride = VIEW_W * 2;
    g_view_dsc.data_size = VIEW_W * VIEW_H * 2;
    g_view_dsc.data = (const uint8_t *) shelf_webview_framebuffer(g_wv);

    g_view_img = lv_image_create(scr);
    lv_image_set_src(g_view_img, &g_view_dsc);
    lv_obj_set_pos(g_view_img, 0, VIEW_Y);
    lv_obj_set_size(g_view_img, VIEW_W, VIEW_H);
    lv_obj_add_flag(g_view_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_view_img, viewport_touch_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(g_view_img, viewport_touch_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(g_view_img, viewport_touch_cb, LV_EVENT_RELEASED, NULL);

    /* ---- Start Page ---- */
    g_start_layer = ui_box(scr, 0, VIEW_Y, VIEW_W, VIEW_H);
    lv_obj_set_style_bg_color(g_start_layer, lv_color_hex(M3_BG), 0);
    lv_obj_set_style_bg_opa(g_start_layer, LV_OPA_COVER, 0);

    lv_obj_t * hero = ui_box(g_start_layer, 20, 18, 440, 108);
    lv_obj_set_style_bg_color(hero, lv_color_hex(M3_TONAL), 0);
    lv_obj_set_style_bg_opa(hero, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(hero, 24, 0);

    lv_obj_t * ht = lv_label_create(hero);
    lv_label_set_text(ht, "Shelf Web · 轻应用容器");
    lv_obj_set_style_text_font(ht, g_font_24, 0);
    lv_obj_set_style_text_color(ht, lv_color_hex(M3_INDIGO), 0);
    lv_obj_set_pos(ht, 20, 18);

    lv_obj_t * hs = lv_label_create(hero);
    lv_label_set_text(hs, "LiteHTML CSS3/Flexbox + QuickJS · 可选本地阅读模式");
    lv_obj_set_style_text_font(hs, g_font_14, 0);
    lv_obj_set_style_text_color(hs, lv_color_hex(M3_MUTED), 0);
    lv_obj_set_pos(hs, 20, 56);

    lv_obj_t * hcap = lv_label_create(hero);
    lv_label_set_text(hcap, "纯端侧渲染 · 6MB 图片/JS 双沙箱 · 后台音乐不中断");
    lv_obj_set_style_text_font(hcap, g_font_12, 0);
    lv_obj_set_style_text_color(hcap, lv_color_hex(M3_PRIMARY), 0);
    lv_obj_set_pos(hcap, 20, 80);

    lv_obj_t * sec = lv_label_create(g_start_layer);
    lv_label_set_text(sec, "快速入口与演示");
    lv_obj_set_style_text_font(sec, g_font_14, 0);
    lv_obj_set_style_text_color(sec, lv_color_hex(M3_MUTED), 0);
    lv_obj_set_pos(sec, 24, 140);

    for (int i = 0; i < kQuickSiteCount; i++) {
        int col = i % 2;
        int row = i / 2;
        int cx = 20 + col * 226;
        int cy = 168 + row * 94;

        lv_obj_t * card = ui_box(g_start_layer, cx, cy, 214, 82);
        lv_obj_set_style_bg_color(card, lv_color_hex(M3_CARD_BG), 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(card, 20, 0);
        lv_obj_set_style_border_color(card, lv_color_hex(M3_BORDER), 0);
        lv_obj_set_style_border_width(card, 1, 0);
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(card, quick_site_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t) i);

        lv_obj_t * dot = ui_box(card, 14, 17, 48, 48);
        lv_obj_set_style_bg_color(dot, lv_color_hex(g_quick_sites[i].color), 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(dot, 24, 0);
        lv_obj_t * bl = lv_label_create(dot);
        lv_label_set_text(bl, g_quick_sites[i].badge);
        lv_obj_set_style_text_font(bl, g_font_18, 0);
        lv_obj_set_style_text_color(bl, lv_color_hex(0xFFFFFF), 0);
        lv_obj_center(bl);

        lv_obj_t * tl = lv_label_create(card);
        lv_label_set_text(tl, g_quick_sites[i].title);
        lv_obj_set_style_text_font(tl, g_font_18, 0);
        lv_obj_set_style_text_color(tl, lv_color_hex(M3_INK), 0);
        lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(tl, 72, 16);
        lv_obj_set_size(tl, 134, 24);

        lv_obj_t * sl = lv_label_create(card);
        lv_label_set_text(sl, g_quick_sites[i].subtitle);
        lv_obj_set_style_text_font(sl, g_font_12, 0);
        lv_obj_set_style_text_color(sl, lv_color_hex(M3_MUTED), 0);
        lv_label_set_long_mode(sl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(sl, 72, 46);
        lv_obj_set_size(sl, 134, 20);
    }

    lv_obj_t * tip = lv_label_create(g_start_layer);
    lv_label_set_text(tip, "提示：复杂图文页可随时点击顶部“阅读”按钮开启纯端侧阅读模式净化排版。");
    lv_obj_set_style_text_font(tip, g_font_12, 0);
    lv_obj_set_style_text_color(tip, lv_color_hex(M3_MUTED), 0);
    lv_label_set_long_mode(tip, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(tip, 24, 560);
    lv_obj_set_size(tip, 432, 48);

    /* ---- Bottom Navigation Bar (52px) ---- */
    g_bot_bar = ui_box(scr, 0, SHELF_H - BOT_BAR_H, SHELF_W, BOT_BAR_H);
    lv_obj_set_style_bg_color(g_bot_bar, lv_color_hex(M3_BAR_BG), 0);
    lv_obj_set_style_bg_opa(g_bot_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(g_bot_bar, lv_color_hex(M3_BORDER), 0);
    lv_obj_set_style_border_width(g_bot_bar, 1, 0);
    lv_obj_set_style_border_side(g_bot_bar, LV_BORDER_SIDE_TOP, 0);

    auto make_nav_icon = [&](int x, const char * icon, lv_event_cb_t cb) {
        lv_obj_t * b = ui_box(g_bot_bar, x, 4, 84, 44);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, cb, LV_EVENT_SHORT_CLICKED, NULL);
        lv_obj_t * ic = shelf_icon_create(b, icon, 0, 0, 24);
        if (ic) {
            lv_obj_center(ic);
            lv_obj_set_style_image_recolor(ic, lv_color_hex(M3_INK), 0);
            lv_obj_set_style_image_recolor_opa(ic, LV_OPA_COVER, 0);
        }
        return b;
    };

    g_btn_back = make_nav_icon(8, "chevron_left", nav_back_cb);
    g_btn_fwd  = make_nav_icon(100, "chevron_right", nav_fwd_cb);
    make_nav_icon(196, "home", nav_home_cb);

    /* QuickJS Toggle Pill */
    g_btn_js = ui_box(g_bot_bar, 294, 8, 84, 36);
    lv_obj_set_style_bg_color(g_btn_js, lv_color_hex(M3_TONAL), 0);
    lv_obj_set_style_bg_opa(g_btn_js, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_btn_js, 18, 0);
    lv_obj_add_flag(g_btn_js, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_btn_js, nav_js_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_btn_js_lbl = lv_label_create(g_btn_js);
    lv_label_set_text(g_btn_js_lbl, "JS 开");
    lv_obj_set_style_text_font(g_btn_js_lbl, g_font_14, 0);
    lv_obj_set_style_text_color(g_btn_js_lbl, lv_color_hex(M3_PRIMARY), 0);
    lv_obj_center(g_btn_js_lbl);

    make_nav_icon(388, "close", nav_exit_cb);

    /* ---- Menu Sheet Overlay ---- */
    g_menu_layer = ui_box(scr, 0, 0, SHELF_W, SHELF_H);
    lv_obj_set_style_bg_color(g_menu_layer, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g_menu_layer, LV_OPA_30, 0);
    lv_obj_add_flag(g_menu_layer, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_menu_layer, menu_backdrop_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * panel = ui_box(g_menu_layer, 116, TOP_BAR_H + 6, 352, 336);
    lv_obj_set_style_bg_color(panel, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(panel, 22, 0);
    lv_obj_set_style_border_color(panel, lv_color_hex(M3_BORDER), 0);
    lv_obj_set_style_border_width(panel, 1, 0);

    lv_obj_t * zt = lv_label_create(panel);
    lv_label_set_text(zt, "页面缩放");
    lv_obj_set_style_text_font(zt, g_font_14, 0);
    lv_obj_set_style_text_color(zt, lv_color_hex(M3_MUTED), 0);
    lv_obj_set_pos(zt, 18, 16);

    static const char * kZoomTxt[4] = { "80%", "100%", "125%", "150%" };
    for (int i = 0; i < 4; i++) {
        lv_obj_t * zp = ui_box(panel, 18 + i * 80, 44, 72, 38);
        lv_obj_set_style_bg_color(zp, lv_color_hex(M3_TONAL), 0);
        lv_obj_set_style_bg_opa(zp, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(zp, 19, 0);
        lv_obj_add_flag(zp, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(zp, zoom_btn_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t) i);
        lv_obj_t * zl = lv_label_create(zp);
        lv_label_set_text(zl, kZoomTxt[i]);
        lv_obj_set_style_text_font(zl, g_font_14, 0);
        lv_obj_center(zl);
        g_zoom_pills[i] = zp;
    }

    /* Reader Mode switch row */
    lv_obj_t * rrow = ui_box(panel, 18, 98, 316, 52);
    lv_obj_set_style_bg_color(rrow, lv_color_hex(M3_CARD_BG), 0);
    lv_obj_set_style_bg_opa(rrow, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(rrow, 16, 0);
    lv_obj_t * rl = lv_label_create(rrow);
    lv_label_set_text(rl, "本地阅读模式");
    lv_obj_set_style_text_font(rl, g_font_18, 0);
    lv_obj_set_style_text_color(rl, lv_color_hex(M3_INK), 0);
    lv_obj_align(rl, LV_ALIGN_LEFT_MID, 14, 0);
    g_menu_reader_sw = lv_switch_create(rrow);
    lv_obj_set_size(g_menu_reader_sw, 54, 30);
    lv_obj_align(g_menu_reader_sw, LV_ALIGN_RIGHT_MID, -14, 0);
    lv_obj_set_style_bg_color(g_menu_reader_sw, lv_color_hex(M3_PRIMARY), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_add_event_cb(g_menu_reader_sw, menu_reader_sw_cb, LV_EVENT_VALUE_CHANGED, NULL);

    /* QuickJS switch row */
    lv_obj_t * jrow = ui_box(panel, 18, 160, 316, 52);
    lv_obj_set_style_bg_color(jrow, lv_color_hex(M3_CARD_BG), 0);
    lv_obj_set_style_bg_opa(jrow, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(jrow, 16, 0);
    lv_obj_t * jl = lv_label_create(jrow);
    lv_label_set_text(jl, "QuickJS 脚本引擎");
    lv_obj_set_style_text_font(jl, g_font_18, 0);
    lv_obj_set_style_text_color(jl, lv_color_hex(M3_INK), 0);
    lv_obj_align(jl, LV_ALIGN_LEFT_MID, 14, 0);
    g_menu_js_sw = lv_switch_create(jrow);
    lv_obj_set_size(g_menu_js_sw, 54, 30);
    lv_obj_align(g_menu_js_sw, LV_ALIGN_RIGHT_MID, -14, 0);
    lv_obj_set_style_bg_color(g_menu_js_sw, lv_color_hex(M3_PRIMARY), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_add_event_cb(g_menu_js_sw, menu_js_sw_cb, LV_EVENT_VALUE_CHANGED, NULL);

    /* Memory status caption */
    g_menu_mem_lbl = lv_label_create(panel);
    lv_label_set_text(g_menu_mem_lbl, "图片缓存 0 KB / 6144 KB");
    lv_obj_set_style_text_font(g_menu_mem_lbl, g_font_12, 0);
    lv_obj_set_style_text_color(g_menu_mem_lbl, lv_color_hex(M3_MUTED), 0);
    lv_obj_set_pos(g_menu_mem_lbl, 22, 226);

    /* Exit button */
    lv_obj_t * exit_btn = ui_box(panel, 18, 264, 316, 52);
    lv_obj_set_style_bg_color(exit_btn, lv_color_hex(0xF6E6EA), 0);
    lv_obj_set_style_bg_opa(exit_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(exit_btn, 16, 0);
    lv_obj_add_flag(exit_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(exit_btn, nav_exit_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * el = lv_label_create(exit_btn);
    lv_label_set_text(el, "退出 Shelf Web 返回桌面");
    lv_obj_set_style_text_font(el, g_font_18, 0);
    lv_obj_set_style_text_color(el, lv_color_hex(0xB3261E), 0);
    lv_obj_center(el);

    lv_obj_add_flag(g_menu_layer, LV_OBJ_FLAG_HIDDEN);

    /* ---- Floating HTML Form Input Bar ---- */
    g_input_bar = ui_box(scr, 0, TOP_BAR_H, SHELF_W, 64);
    lv_obj_set_style_bg_color(g_input_bar, lv_color_hex(M3_BAR_BG), 0);
    lv_obj_set_style_bg_opa(g_input_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(g_input_bar, lv_color_hex(M3_PRIMARY), 0);
    lv_obj_set_style_border_width(g_input_bar, 2, 0);
    lv_obj_set_style_border_side(g_input_bar, LV_BORDER_SIDE_BOTTOM, 0);

    g_input_ta = lv_textarea_create(g_input_bar);
    lv_obj_set_pos(g_input_ta, 12, 10);
    lv_obj_set_size(g_input_ta, 370, 44);
    lv_textarea_set_one_line(g_input_ta, true);
    lv_obj_set_style_bg_color(g_input_ta, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(g_input_ta, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_input_ta, 16, 0);
    lv_obj_set_style_text_font(g_input_ta, g_font_14, 0);
    lv_obj_set_style_pad_top(g_input_ta, 10, 0);
    lv_obj_add_event_cb(g_input_ta, input_ready_cb, LV_EVENT_READY, NULL);

    lv_obj_t * in_ok = ui_box(g_input_bar, 390, 10, 78, 44);
    lv_obj_set_style_bg_color(in_ok, lv_color_hex(M3_PRIMARY), 0);
    lv_obj_set_style_bg_opa(in_ok, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(in_ok, 16, 0);
    lv_obj_add_flag(in_ok, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(in_ok, input_ready_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * iol = lv_label_create(in_ok);
    lv_label_set_text(iol, "确定");
    lv_obj_set_style_text_font(iol, g_font_14, 0);
    lv_obj_set_style_text_color(iol, lv_color_hex(0xFFFFFF), 0);
    lv_obj_center(iol);
    lv_obj_add_flag(g_input_bar, LV_OBJ_FLAG_HIDDEN);

    /* ---- Toast Pill ---- */
    g_toast_box = ui_box(scr, 40, SHELF_H - BOT_BAR_H - 64, 400, 44);
    lv_obj_set_style_bg_color(g_toast_box, lv_color_hex(0x313033), 0);
    lv_obj_set_style_bg_opa(g_toast_box, LV_OPA_90, 0);
    lv_obj_set_style_radius(g_toast_box, 22, 0);
    g_toast_lbl = lv_label_create(g_toast_box);
    lv_label_set_text(g_toast_lbl, "");
    lv_obj_set_style_text_font(g_toast_lbl, g_font_14, 0);
    lv_obj_set_style_text_color(g_toast_lbl, lv_color_hex(0xF4EFF4), 0);
    lv_obj_center(g_toast_lbl);
    lv_obj_add_flag(g_toast_box, LV_OBJ_FLAG_HIDDEN);

    update_chrome_ui();
}

/* ---------------- Main Tick ---------------- */

static void app_tick_cb(lv_timer_t *)
{
    if (!g_wv) return;
    if (shelf_webview_poll(g_wv)) {
        if (g_view_img && !g_show_start) lv_obj_invalidate(g_view_img);
        update_chrome_ui();
    }

    /* Inertial scrolling */
    if (!g_touch_down && !g_show_start && (fabsf(g_vel_x) > 0.6f || fabsf(g_vel_y) > 0.6f)) {
        shelf_webview_scroll_by(g_wv, (int) lroundf(g_vel_x), (int) lroundf(g_vel_y));
        if (g_view_img) lv_obj_invalidate(g_view_img);
        g_vel_x *= 0.88f;
        g_vel_y *= 0.88f;
    }

    /* Animated progress bar */
    bool loading = shelf_webview_is_loading(g_wv);
    if (loading) {
        int target = shelf_webview_get_progress(g_wv);
        if (target < 12) target = 12;
        if (g_prog_vis < (float) target) g_prog_vis += ((float) target - g_prog_vis) * 0.25f + 0.5f;
        lv_obj_clear_flag(g_prog_bar, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_width(g_prog_bar, (int)(SHELF_W * g_prog_vis / 100.0f));
        lv_obj_move_foreground(g_prog_bar);
    } else if (g_prog_vis > 0.1f) {
        g_prog_vis = 0.0f;
        lv_obj_add_flag(g_prog_bar, LV_OBJ_FLAG_HIDDEN);
    }

    /* Toast auto-dismiss */
    if (g_toast_hide_at > 0 && now_ms() >= g_toast_hide_at) {
        g_toast_hide_at = 0;
        if (g_toast_box) lv_obj_add_flag(g_toast_box, LV_OBJ_FLAG_HIDDEN);
    }
}

/* ---------------- Display / Host Preview Harness ---------------- */

#ifdef HOST_PREVIEW
static uint16_t g_host_fb[SHELF_W * SHELF_H];

static void host_flush_cb(lv_display_t * disp, const lv_area_t * area, uint8_t * px_map)
{
    uint16_t * src = (uint16_t *) px_map;
    for (int y = area->y1; y <= area->y2; y++) {
        int w = area->x2 - area->x1 + 1;
        memcpy(&g_host_fb[y * SHELF_W + area->x1], src, (size_t) w * 2);
        src += w;
    }
    lv_display_flush_ready(disp);
}

static void host_save_raw(const char * dir, const char * name)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE * f = fopen(path, "wb");
    if (!f) return;
    fwrite(g_host_fb, 2, SHELF_W * SHELF_H, f);
    fclose(f);
    fprintf(stderr, "wrote %s\n", path);
}

static void host_advance(int ms)
{
    for (int t = 0; t < ms; t += 16) {
        app_tick_cb(NULL);
        lv_timer_handler();
        usleep(2000);
    }
}
#else
static void find_touch(char * out, size_t size)
{
    out[0] = '\0';
    for (int i = 0; i < 8; i++) {
        char name_path[96];
        snprintf(name_path, sizeof(name_path), "/sys/class/input/event%d/device/name", i);
        FILE * f = fopen(name_path, "r");
        if (!f) continue;
        char name[64] = "";
        if (fgets(name, sizeof(name), f)) {
            if (strstr(name, "hyn") || strstr(name, "goodix")) {
                snprintf(out, size, "/dev/input/event%d", i);
                fclose(f);
                return;
            }
        }
        fclose(f);
    }
    for (int i = 0; i < 2; i++) {
        char path[32];
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        if (access(path, R_OK) == 0) {
            snprintf(out, size, "%s", path);
            return;
        }
    }
}
#endif

int main(int argc, char ** argv)
{
    signal(SIGPIPE, SIG_IGN);

    const char * preview_dir = NULL;
    const char * initial_url = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--preview") == 0 && i + 1 < argc) {
            preview_dir = argv[++i];
        } else if (argv[i][0] != '-') {
            initial_url = argv[i];
        }
    }
    (void) preview_dir;

    lv_init();
    lv_tick_set_cb(lv_tick_cb);

    lv_display_t * disp = NULL;
#ifdef HOST_PREVIEW
    disp = lv_display_create(SHELF_W, SHELF_H);
    static uint16_t draw_buf[SHELF_W * 80];
    lv_display_set_buffers(disp, draw_buf, NULL, sizeof(draw_buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, host_flush_cb);
#else
    disp = lv_linux_fbdev_create();
    if (!disp || lv_linux_fbdev_set_file(disp, "/dev/fb0") != LV_RESULT_OK) {
        fprintf(stderr, "shelf-web: cannot open /dev/fb0\n");
        return 1;
    }
    char rot[512];
    shelf_path_local(rot, sizeof(rot), "/rotate180");
    if (access(rot, F_OK) == 0) lv_display_set_rotation(disp, LV_DISPLAY_ROTATION_180);

    char touch[64];
    find_touch(touch, sizeof(touch));
    if (touch[0]) {
        lv_indev_t * indev = lv_evdev_create(LV_INDEV_TYPE_POINTER, touch);
        if (indev) lv_indev_set_display(indev, disp);
    }
#endif

    g_font_12 = load_lv_font(12);
    g_font_14 = load_lv_font(14);
    g_font_18 = load_lv_font(18);
    g_font_24 = load_lv_font(24);
    g_font_30 = g_font_24;
    g_font_40 = g_font_24;
    g_font_48 = g_font_24;
    g_font_72 = g_font_24;

    shelf_webview_callbacks_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.on_toast = on_wv_toast;
    cbs.on_input_focus = on_wv_input_focus;
    cbs.on_state_change = on_wv_state_change;

    g_wv = shelf_webview_create(VIEW_W, VIEW_H, &cbs);
    shelf_ime_init();
    build_ui();

    if (initial_url && initial_url[0]) {
        navigate_input_string(initial_url);
    }

    lv_timer_create(app_tick_cb, 16, NULL);

#ifdef HOST_PREVIEW
    if (preview_dir) {
        /* 1. Start Page */
        host_advance(160);
        host_save_raw(preview_dir, "web_start.raw");

        /* 2. QuickJS Interactive Light-App Demo + real simulated click on +1 & Toast buttons */
        open_js_demo_page();
        host_advance(120);
        char js_out[128] = "";
        shelf_webview_eval_js(g_wv,
            "document.getElementById('btnAdd').__triggerClick();"
            "document.getElementById('btnAdd').__triggerClick();"
            "document.getElementById('btnToast').__triggerClick();"
            "document.getElementById('cnt').textContent;",
            js_out, sizeof(js_out));
        fprintf(stderr, "QuickJS live click test cnt=%s\n", js_out);
        if (g_view_img) lv_obj_invalidate(g_view_img);
        host_advance(120);
        host_save_raw(preview_dir, "web_js_demo.raw");

        /* 3. Complex Portal Page with Reader Mode OFF */
        open_reader_demo_page();
        g_toast_hide_at = 1; /* clear toast */
        host_advance(120);
        host_save_raw(preview_dir, "web_reader_off.raw");

        /* 4. Same Page with Local Reader Mode ON */
        shelf_webview_set_reader_mode(g_wv, true);
        if (g_view_img) lv_obj_invalidate(g_view_img);
        update_chrome_ui();
        host_advance(120);
        host_save_raw(preview_dir, "web_reader_on.raw");

        /* 5. Live HTTPS Bing China search test */
        shelf_webview_set_reader_mode(g_wv, false);
        navigate_input_string("HiBy R1");
        int64_t t0 = now_ms();
        while (now_ms() - t0 < 6000) {
            app_tick_cb(NULL);
            lv_timer_handler();
            usleep(16000);
            if (now_ms() - t0 > 500 && !shelf_webview_is_loading(g_wv)) break;
        }
        host_advance(200);
        fprintf(stderr, "ShelfWeb live HTTPS test: url=%s title=%s reader_rec=%d\n",
                shelf_webview_get_url(g_wv), shelf_webview_get_title(g_wv),
                (int) shelf_webview_reader_recommended(g_wv));
        host_save_raw(preview_dir, "web_https.raw");

        g_quit_req = true;
    }
#endif

    while (!g_quit_req) {
        lv_timer_handler();
        usleep(3000);
    }

    shelf_webview_destroy(g_wv);
    return 0;
}
