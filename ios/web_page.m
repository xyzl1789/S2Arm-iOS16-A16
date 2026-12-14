// 离线网页小程序的苹果网页视图（约定见 runtime/include/s2a_web_page.h；服务层 services/S2A.Services/WebPage.cs）：游戏自带的 HtmlDocument 页面
//   用 WKWebView 盖在游戏画面上显示，iOS 与 Mac 玩家前端共用这一份（Mac 由 launchers/macos/build.mk 收进宿主）。
//   页面经自有方案 s2aweb://doc/<文档路径> 从页面根目录取文件（页面脚本能 XMLHttpRequest 读自己的其他文件）；文档开头注入的脚本（SHIM）给出 Switch 浏览器的
//   JavaScript 扩展与手柄：window.nx（message 事件、sendMessage、endApplet、页脚按键 setAssign / unsetAssign，其余任意深度记一行后忽略）、
//   navigator.getGamepads（标准映射）、方向键 / 左摇杆 = 方向键事件 + 空间导航移焦点、A = keyCode 32 并点击焦点处、B = 返回或在首页结束（退出原因 1）。
//   结束：跳到回调 URL 前缀（原因 3，最后 URL = 那个 URL）、window.close()（4）、nx.endApplet（0）、页面进程没了（4）；游戏要求结束走 close（服务层自己按 2 交回）。
//   输入：服务层输入泵在页面显示时把一号手柄写进公用分发（s2a_host_web_pad），这里 60 Hz 读（s2a_web_pad_peek），变化才送页面；显示那一刻按着的键松开前不算。
//   页面 1280x720 按 16:9 等比放进游戏画面区，没画的地方透明（看得到后面的游戏画面）。iOS 放在虚拟手柄下面（手柄照常能按），Mac 放在游戏视图的最底层子视图。
// Portions adapted from nxnative (https://github.com/seedds/nxnative, dm/host/web_apple.m at 34a7b06a96d9), Copyright (c) 2026 seedds, MIT License
//   （许可全文 runtime/rewriter/LICENSES/nxnative-MIT.txt）。改动：接 S2Arm 的原生分发与页面 id、去掉按键图标字体替身（宿主没有这份字体）、按 S2Arm 的视图层次挂载。
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE
#import <UIKit/UIKit.h>
typedef UIView S2AWebView;
#else
#import <Cocoa/Cocoa.h>
#import <QuartzCore/CAMetalLayer.h>
typedef NSView S2AWebView;
#endif
#import <WebKit/WebKit.h>
#include <stdatomic.h>
#include <stdlib.h>
#include "../runtime/src/native.h"   // 相对路径：Mac 宿主的头文件路径没有 runtime/src（同 ldn_lan.m）
#include "s2a_web_page.h"
#include "s2a_loadprog.h"   // s2a_load_first_frame：页面显示即画面已有内容，首启加载页收起

static NSString *const SHIM = @"\n"
    "(function () {\n"
    "  if (window.__dm) return;\n"
    "  var cfg = window.__dm_cfg || {};\n"
    "  var post = function (m) { try { window.webkit.messageHandlers.s2a.postMessage(m); } catch (e) {} };\n"
    "  ['log', 'warn', 'error'].forEach(function (k) {\n"
    "    var f = console[k];\n"
    "    console[k] = function () { post({k: 'log', d: k + ': ' + Array.prototype.map.call(arguments, String).join(' ')}); return f.apply(console, arguments); };\n"
    "  });\n"
    "  window.addEventListener('error', function (e) { post({k: 'log', d: 'error: ' + e.message + ' (' + e.filename + ':' + e.lineno + ')'}); });\n"
    "  var seen = {};\n"
    "  var once = function (key, text) { if (!seen[key]) { seen[key] = 1; post({k: 'log', d: text}); } };\n"
    "  // What the host does not implement is a logged no-op, at any depth (nx.playReport.incrementCounter as much as nx.foo): a function whose own properties are such no-ops too\n"
    "  var noop = function (name) {\n"
    "    var f = function () { once(name, 'nx.' + name + ' is not implemented by the host; ignored'); };\n"
    "    return new Proxy(f, {get: function (t, p) { return p in t || typeof p !== 'string' || p === 'then' || p === 'toJSON' ? t[p] : noop(name + '.' + p); }});\n"
    "  };\n"
    "  var stub = function (o, prefix) {\n"
    "    return new Proxy(o, {get: function (t, p) { return p in t || typeof p !== 'string' || p === 'then' || p === 'toJSON' ? t[p] : noop(prefix + p); }});\n"
    "  };\n"
    "  var nop = function () {};\n"
    "  // The footer's buttons: true = the browser's own action (B: back), false = none (unsetAssign), a function = the page's\n"
    "  var assign = {B: true};\n"
    "  var listeners = {};\n"
    "  var nx = {\n"
    "    addEventListener: function (t, f) { (listeners[t] = listeners[t] || []).push(f); },\n"
    "    removeEventListener: function (t, f) { listeners[t] = (listeners[t] || []).filter(function (x) { return x !== f; }); },\n"
    "    sendMessage: function (s) { post({k: 'msg', d: String(s)}); return true; },\n"
    "    endApplet: function () { post({k: 'end', r: 0}); },\n"
    "    setCursorScrollSpeed: nop,\n"
    "    // The browser's system sounds (focus moves, decisions, the footer: SeWebNaviFocus, SeWebLinkDecide, SeFooterDecideBack…) are the web applet's own data, which the host\n"
    "    // does not have: silent\n"
    "    playSystemSe: function (name) { once('se ' + name, 'nx.playSystemSe(\"' + name + '\"): the host has no system sounds; silent'); },\n"
    "    // Play reports are the console's usage telemetry: nothing to send them to\n"
    "    playReport: stub({setCounterSetIdentifier: nop, incrementCounter: nop}, 'playReport.'),\n"
    "    footer: stub({\n"
    "      setAssign: function (b, label, fn) { assign[b] = typeof fn === 'function' ? fn : true; },\n"
    "      unsetAssign: function (b) { assign[b] = false; },\n"
    "      setFixed: function () {}\n"
    "    }, 'footer.')\n"
    "  };\n"
    "  window.nx = stub(nx, '');\n"
    "  // The browser's own close(): the Switch's web applet ends with exit reason 4 (window closed, no last URL). Pages use it as their confirm button with no navigation\n"
    "  window.close = function () { post({k: 'end', r: 4}); };\n"
    "\n"
    "  // Sounds follow the host's audio: muted, every connection to the speakers goes through a gain of 0 (the sounds still play and end, for pages that wait for them)\n"
    "  if (cfg.muted && window.AudioNode) {\n"
    "    var connect = AudioNode.prototype.connect, quiet = new WeakMap();\n"
    "    AudioNode.prototype.connect = function (dst) {\n"
    "      if (dst instanceof AudioDestinationNode) {\n"
    "        var g = quiet.get(dst.context);\n"
    "        if (!g) { g = dst.context.createGain(); g.gain.value = 0; connect.call(g, dst); quiet.set(dst.context, g); }\n"
    "        arguments[0] = g;\n"
    "      }\n"
    "      return connect.apply(this, arguments);\n"
    "    };\n"
    "    document.addEventListener('play', function (e) { e.target.muted = true; }, true);\n"
    "  }\n"
    "  // The page's look as on the Switch: no focus ring when it asks for none, a sans-serif default with the button icons of the Nintendo extension font (the host's stand-in,\n"
    "  // at their private-use code points), and its :focus rules on the focused element whether or not the window is focused (WebKit matches :focus only in the key window,\n"
    "  // and on the iPhone the web view never takes the keyboard): each such rule is copied for [data-dm-focus], which follows the focus\n"
    "  var style = function () {\n"
    "    var m = document.querySelector('meta[name=\"focus-ring-visibility\"]'), s = document.createElement('style');\n"
    "    s.textContent = 'html{font-family:-apple-system,\"Helvetica Neue\",Helvetica,Arial,sans-serif;-webkit-tap-highlight-color:transparent;-webkit-user-select:none;-webkit-touch-callout:none}' +\n"
    "      (m && m.content === 'hidden' ? ':focus,[data-dm-focus]{outline:none!important}' : '');\n"
    "    (document.head || document.documentElement).insertBefore(s, (document.head || document.documentElement).firstChild);\n"
    "  };\n"
    "  var mark = function (el) {\n"
    "    var o = document.querySelectorAll('[data-dm-focus]');\n"
    "    for (var i = 0; i < o.length; i++) if (o[i] !== el) o[i].removeAttribute('data-dm-focus');\n"
    "    if (el && el !== document.body && el !== document.documentElement && el.setAttribute) el.setAttribute('data-dm-focus', '');\n"
    "  };\n"
    "  var mirror = function () {\n"
    "    var out = [];\n"
    "    var walk = function (rules) {\n"
    "      for (var i = 0; i < rules.length; i++) {\n"
    "        var r = rules[i];\n"
    "        if (r.selectorText && r.selectorText.indexOf(':focus') >= 0) out.push(r.cssText.replace(/:focus(?![-\\w])/g, '[data-dm-focus]'));\n"
    "        else if (r.cssRules && r.media) { var k = out.length; walk(r.cssRules); if (out.length > k) out.splice(k, 0, '@media ' + r.media.mediaText + '{'), out.push('}'); }\n"
    "      }\n"
    "    };\n"
    "    for (var i = 0; i < document.styleSheets.length; i++) { try { walk(document.styleSheets[i].cssRules); } catch (e) {} }\n"
    "    var s = document.createElement('style'); s.textContent = out.join('\\n'); document.head.appendChild(s);\n"
    "    mark(document.activeElement);\n"
    "    first();\n"
    "  };\n"
    "  document.addEventListener('focus', function (e) { mark(e.target); }, true);\n"
    "  document.addEventListener('blur', function () { setTimeout(function () { mark(document.activeElement); }, 0); }, true);\n"
    "  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', style); else style();\n"
    "  window.addEventListener('load', mirror);\n"
    "\n"
    "  // The controller: host bits (nn::hid::NpadButton: A0 B1 X2 Y3 LS4 RS5 L6 R7 ZL8 ZR9 +10 −11 left12 up13 right14 down15) in the standard mapping's order\n"
    "  var STD = [1, 0, 3, 2, 6, 7, 8, 9, 11, 10, 4, 5, 13, 15, 12, 14];\n"
    "  var cur = 0, unread = 0, axes = [0, 0, 0, 0];\n"
    "  var pad = function () {\n"
    "    var b = cur | unread; unread = 0;\n"
    "    return {id: 'Nintendo Switch Controller', index: 0, connected: true, mapping: 'standard', timestamp: performance.now(),\n"
    "            buttons: STD.map(function (k) { var p = (b >> k & 1) === 1; return {pressed: p, touched: p, value: p ? 1 : 0}; }), axes: axes.slice()};\n"
    "  };\n"
    "  try { Object.defineProperty(Navigator.prototype, 'getGamepads', {configurable: true, value: function () { return [pad(), null, null, null]; }}); } catch (e) {}\n"
    "\n"
    "  // The Switch browser's spatial navigation: the D-pad moves the focus to the nearest focusable element in its direction, as the default action of the arrow key, so a page\n"
    "  // that prevents the key (some pages turn Left / Right off) or moves the focus in its own handler (their wrap from the last entry to the first) keeps\n"
    "  // what it did. With nothing in that direction the box the focus is in, or the page, scrolls. A synthetic key event has no default action in WebKit, so the host does it.\n"
    "  // At load the first element in tab order takes the focus when the page gave it to none, as on the Switch, where there is always a focused element for A to press\n"
    "  var FOCUSABLE = 'a[href],area[href],button,input,select,textarea,iframe,summary,[tabindex],[contenteditable]';\n"
    "  var focused = function () { var a = document.activeElement; return a && a !== document.body && a !== document.documentElement ? a : null; };\n"
    "  var candidates = function () {\n"
    "    return Array.prototype.filter.call(document.querySelectorAll(FOCUSABLE), function (el) {\n"
    "      if (el.tabIndex < 0 || el.disabled || (el.closest && el.closest('[inert]'))) return false;\n"
    "      var r = el.getBoundingClientRect(); if (r.width <= 0 || r.height <= 0) return false;\n"
    "      return getComputedStyle(el).visibility !== 'hidden';\n"
    "    });\n"
    "  };\n"
    "  var take = function (el) { el.focus(); return document.activeElement === el; };\n"
    "  var first = function () {\n"
    "    if (focused()) return;\n"
    "    var c = candidates().map(function (el, i) { return {el: el, k: el.tabIndex > 0 ? el.tabIndex : 1e9, i: i}; });\n"
    "    c.sort(function (a, b) { return a.k - b.k || a.i - b.i; });   // positive tab indices first, in order; then document order\n"
    "    for (var i = 0; i < c.length; i++) if (take(c[i].el)) return;\n"
    "  };\n"
    "  var navigate = function (dx, dy) {\n"
    "    var cur = focused(), w = innerWidth, h = innerHeight;\n"
    "    // No focus: from the viewport's edge facing the direction\n"
    "    var f = cur ? cur.getBoundingClientRect() : {left: dx < 0 ? w : 0, right: dx > 0 ? 0 : w, top: dy < 0 ? h : 0, bottom: dy > 0 ? 0 : h};\n"
    "    var fc = dx ? (f.top + f.bottom) / 2 : (f.left + f.right) / 2;\n"
    "    var best = candidates().filter(function (el) { return el !== cur; }).map(function (el) {\n"
    "      var c = el.getBoundingClientRect();\n"
    "      // Ahead: its far edge past the focus's far edge and its centre past the focus's centre\n"
    "      var ahead = dx > 0 ? c.right > f.right && c.left + c.right > f.left + f.right : dx < 0 ? c.left < f.left && c.left + c.right < f.left + f.right :\n"
    "                  dy > 0 ? c.bottom > f.bottom && c.top + c.bottom > f.top + f.bottom : c.top < f.top && c.top + c.bottom < f.top + f.bottom;\n"
    "      if (!ahead) return null;\n"
    "      var gap = Math.max(0, dx > 0 ? c.left - f.right : dx < 0 ? f.left - c.right : dy > 0 ? c.top - f.bottom : f.top - c.bottom);\n"
    "      var lap = dx ? Math.min(c.bottom, f.bottom) - Math.max(c.top, f.top) : Math.min(c.right, f.right) - Math.max(c.left, f.left);\n"
    "      var off = Math.abs((dx ? (c.top + c.bottom) / 2 : (c.left + c.right) / 2) - fc);\n"
    "      // The CSS spatial navigation draft's weights: off to the side counts 30 times going left or right, twice going up or down; among those in line, the most centred\n"
    "      return {el: el, s: gap + Math.max(0, -lap) * (dx ? 30 : 2) + off / 1000};\n"
    "    }).filter(Boolean).sort(function (a, b) { return a.s - b.s; });\n"
    "    for (var i = 0; i < best.length; i++) if (take(best[i].el)) return;\n"
    "    for (var b = cur && cur.parentElement; b && b !== document.body && b !== document.documentElement; b = b.parentElement) {\n"
    "      var s = getComputedStyle(b), o = dx ? s.overflowX : s.overflowY;\n"
    "      if ((o === 'auto' || o === 'scroll') && (dx ? b.scrollWidth > b.clientWidth : b.scrollHeight > b.clientHeight)) { b.scrollBy(dx * 64, dy * 64); return; }\n"
    "    }\n"
    "    window.scrollBy(dx * 64, dy * 64);\n"
    "  };\n"
    "  var NAV = {37: [-1, 0], 38: [0, -1], 39: [1, 0], 40: [0, 1]};\n"
    "\n"
    "  var KEYS = {37: ['ArrowLeft', 'ArrowLeft'], 38: ['ArrowUp', 'ArrowUp'], 39: ['ArrowRight', 'ArrowRight'], 40: ['ArrowDown', 'ArrowDown'], 32: [' ', 'Space']};\n"
    "  var target = function () { var a = document.activeElement; return a && a !== document.documentElement ? a : document.body || document.documentElement; };\n"
    "  var key = function (type, code, repeat, at) {\n"
    "    var e = new KeyboardEvent(type, {key: KEYS[code][0], code: KEYS[code][1], bubbles: true, cancelable: true, repeat: !!repeat});\n"
    "    Object.defineProperty(e, 'keyCode', {get: function () { return code; }});\n"
    "    Object.defineProperty(e, 'which', {get: function () { return code; }});\n"
    "    var t = at || target(), was = document.activeElement, r = t.dispatchEvent(e);\n"
    "    if (type === 'keydown' && NAV[code] && r && document.activeElement === was) navigate(NAV[code][0], NAV[code][1]);\n"
    "    if (cfg.debug && type === 'keydown') { var a = document.activeElement; post({k: 'log', d: 'key ' + code + ' at ' + (t.id || t.tagName) + ' -> focus ' + (a && (a.id || a.tagName)) + (a && a.matches(':focus') ? ' (:focus)' : ' (not :focus)') + ' hasFocus ' + document.hasFocus()}); }\n"
    "    return r;\n"
    "  };\n"
    "  var clickable = function (el) { return el && el.closest && el.closest('a[href],button,input,select,textarea,label,summary,[onclick]'); };\n"
    "  var pressA = function (at, fromClick) {\n"
    "    var el = at || target(), go = key('keydown', 32, false, el);\n"
    "    key('keyup', 32, false, el);\n"
    "    if (go && !fromClick && clickable(el)) el.click();\n"
    "  };\n"
    "  var footer = function (b) {\n"
    "    var a = assign[b];\n"
    "    if (typeof a === 'function') { a(); return; }\n"
    "    if (a !== true || b !== 'B') return;\n"
    "    post({k: 'back'});   // the web view knows whether there is a page to go back to (history.length also counts the pages ahead, after a back)\n"
    "  };\n"
    "  // Arrow keys from the D-pad and the left stick (half way), repeated after `delay` frames every `pulse` frames while held\n"
    "  var DIRS = [[37, 12, 0, -1], [38, 13, 1, -1], [39, 14, 0, 1], [40, 15, 1, 1]];   // key, host bit, axis, its sign (the page's axes: right and down positive)\n"
    "  var delay = cfg.repeat_delay || 30, pulse = cfg.repeat_pulse || 6, held = {};\n"
    "  var dirs = function (b) {\n"
    "    var d = 0;\n"
    "    DIRS.forEach(function (x, i) { if ((b >> x[1] & 1) || axes[x[2]] * x[3] > 0.5) d |= 1 << i; });\n"
    "    return d;\n"
    "  };\n"
    "  var lastDirs = 0;\n"
    "  window.__dm = {\n"
    "    pad: function (b, lx, ly, rx, ry) {\n"
    "      var was = cur, down = b & ~was;\n"
    "      cur = b; unread |= down;\n"
    "      axes = [lx / 32767, -ly / 32767, rx / 32767, -ry / 32767];\n"
    "      var d = dirs(b), now = performance.now();\n"
    "      DIRS.forEach(function (x, i) {\n"
    "        var on = d >> i & 1, before = lastDirs >> i & 1;\n"
    "        if (on && !before) { held[x[0]] = now + delay * 1000 / 60; key('keydown', x[0]); }\n"
    "        if (!on && before) { delete held[x[0]]; key('keyup', x[0]); }\n"
    "      });\n"
    "      lastDirs = d;\n"
    "      if (down & 1) pressA();\n"
    "      if (down & 2) footer('B');\n"
    "      if (down & 4) footer('X');\n"
    "      if (down & 8) footer('Y');\n"
    "      if (down & 0x400) footer('Plus');\n"
    "      if (down & 0x800) footer('Minus');\n"
    "    },\n"
    "    recv: function (s) { (listeners.message || []).forEach(function (f) { try { f({type: 'message', data: s}); } catch (e) { console.error(e && e.message); } }); },\n"
    "    show: function () { lastDirs = 0; held = {}; cur = unread = 0; }\n"
    "  };\n"
    "  var tick = function () {\n"
    "    var now = performance.now();\n"
    "    Object.keys(held).forEach(function (k) { if (now >= held[k]) { held[k] = now + pulse * 1000 / 60; key('keydown', +k, true); } });\n"
    "    requestAnimationFrame(tick);\n"
    "  };\n"
    "  requestAnimationFrame(tick);\n"
    "  // A click or a touch: what it lands on takes the focus and A is pressed there (pages made for the controller act on A alone)\n"
    "  document.addEventListener('click', function (e) {\n"
    "    var el = clickable(e.target) || (e.target && e.target.closest && e.target.closest('[tabindex]'));\n"
    "    if (!e.isTrusted || !el) return;\n"
    "    if (el.focus) el.focus();\n"
    "    pressA(el, true);\n"
    "  }, true);\n"
    "})();\n";

@interface S2AWebBox : S2AWebView <WKNavigationDelegate>
@property (nonatomic, strong) WKWebView *web;
@property (nonatomic, copy) NSString *dir, *callback, *top;   // top：文档路径的第一层目录
@property (nonatomic) int64_t ident;
@property (nonatomic) s2a_web_msg_cb msg;
@property (nonatomic) s2a_web_ended_cb ended;
@property (nonatomic) BOOL shown, loaded, closed;
@property (nonatomic, strong) NSMutableArray<NSString *> *pending;   // 页面加载完之前游戏发来的内容消息
@property (nonatomic, strong) NSTimer *timer;
@property (nonatomic) uint64_t mask, lastB; @property (nonatomic) int32_t lastAx0, lastAx1, lastAx2, lastAx3;
@end
// 配置对方案处理与脚本消息是强引用：经这个弱引用中转，页面关了视图才能释放
@interface S2AWebRelay : NSObject <WKScriptMessageHandler, WKURLSchemeHandler>
@property (nonatomic, weak) S2AWebBox *box;
@end
@interface S2AWebBox ()
- (void)serve:(id<WKURLSchemeTask>)t;
- (void)script:(WKScriptMessage *)m;
@end
@implementation S2AWebRelay
- (void)webView:(WKWebView *)wv startURLSchemeTask:(id<WKURLSchemeTask>)t {
    (void)wv; S2AWebBox *b = _box;
    if (b) [b serve:t];
    else [t didFailWithError:[NSError errorWithDomain:NSURLErrorDomain code:NSURLErrorCancelled userInfo:nil]];
}
- (void)webView:(WKWebView *)wv stopURLSchemeTask:(id<WKURLSchemeTask>)t { (void)wv; (void)t; }
- (void)userContentController:(WKUserContentController *)uc didReceiveScriptMessage:(WKScriptMessage *)m { (void)uc; [_box script:m]; }
@end

static S2AWebBox *g_box;   // 正显示的页面（主线程读写）

static NSString *js_string(NSString *s) {   // JavaScript 字符串字面量
    NSData *d = [NSJSONSerialization dataWithJSONObject:@[s ?: @""] options:0 error:nil];
    NSString *a = d ? [[NSString alloc] initWithData:d encoding:NSUTF8StringEncoding] : nil;
    return a ? [a substringWithRange:NSMakeRange(1, a.length - 2)] : @"\"\"";
}
static NSString *mime(NSString *ext) {
    NSDictionary *m = @{@"html": @"text/html", @"htm": @"text/html", @"css": @"text/css", @"js": @"text/javascript", @"json": @"application/json", @"png": @"image/png",
                        @"jpg": @"image/jpeg", @"jpeg": @"image/jpeg", @"gif": @"image/gif", @"webp": @"image/webp", @"svg": @"image/svg+xml", @"wav": @"audio/wav",
                        @"mp3": @"audio/mpeg", @"ogg": @"audio/ogg", @"m4a": @"audio/mp4", @"mp4": @"video/mp4", @"webm": @"video/webm", @"woff": @"font/woff",
                        @"woff2": @"font/woff2", @"ttf": @"font/ttf", @"otf": @"font/otf", @"txt": @"text/plain", @"xml": @"application/xml"};
    return m[ext.lowercaseString] ?: @"application/octet-stream";
}

#if TARGET_OS_IPHONE
UIView *s2a_ios_root_view(void) __attribute__((weak_import));   // ios/app.m
CGRect s2a_ios_game_area(void) __attribute__((weak_import));    // ios/play_layout.m：游戏画面在根视图里的区域（空 = 整个根视图）
#endif

@implementation S2AWebBox
- (instancetype)initWithDir:(NSString *)dir callback:(NSString *)cb delay:(unsigned)delay pulse:(unsigned)pulse {
    if (!(self = [super initWithFrame:CGRectZero])) return nil;
    _dir = dir; _callback = cb; _pending = [NSMutableArray array];
    WKWebViewConfiguration *c = [WKWebViewConfiguration new];
    S2AWebRelay *relay = [S2AWebRelay new]; relay.box = self;
    [c setURLSchemeHandler:relay forURLScheme:@"s2aweb"];
    c.mediaTypesRequiringUserActionForPlayback = WKAudiovisualMediaTypeNone;
#if TARGET_OS_IPHONE
    c.allowsInlineMediaPlayback = YES;
#endif
    const char *dbg = getenv("S2A_WEB_LOG");   // S2A_WEB_LOG=1：页面收到的每个键、之后焦点在哪
    NSString *cfg = [NSString stringWithFormat:@"window.__dm_cfg={muted:false,repeat_delay:%u,repeat_pulse:%u,debug:%s};", delay, pulse, dbg && atoi(dbg) ? "true" : "false"];
    [c.userContentController addUserScript:[[WKUserScript alloc] initWithSource:[cfg stringByAppendingString:SHIM] injectionTime:WKUserScriptInjectionTimeAtDocumentStart forMainFrameOnly:NO]];
    [c.userContentController addScriptMessageHandler:relay name:@"s2a"];
    _web = [[WKWebView alloc] initWithFrame:CGRectMake(0, 0, 1280, 720) configuration:c];
    _web.navigationDelegate = self;
#if TARGET_OS_IPHONE
    _web.opaque = NO; _web.backgroundColor = UIColor.clearColor; _web.scrollView.backgroundColor = UIColor.clearColor;
    _web.scrollView.scrollEnabled = NO; _web.scrollView.bounces = NO; _web.scrollView.contentInsetAdjustmentBehavior = UIScrollViewContentInsetAdjustmentNever;
    self.backgroundColor = UIColor.clearColor; self.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
#else
    [_web setValue:@NO forKey:@"drawsBackground"];   // 页面没画的地方透明
    self.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
#endif
    [self addSubview:_web];
    [self setHiddenState:YES];
    return self;
}
- (void)setHiddenState:(BOOL)h {   // 隐藏：不画、不收输入，但仍在窗口里，脚本与计时器照常全速跑（开局隐藏的页面在后台加载）
#if TARGET_OS_IPHONE
    self.alpha = h ? 0 : 1;
#else
    self.alphaValue = h ? 0 : 1;
#endif
}
// 页面的 1280x720 等比放进游戏画面区（16:9 居中）
- (void)place {
    CGRect area = self.bounds;
#if TARGET_OS_IPHONE
    if (s2a_ios_game_area) { CGRect g = s2a_ios_game_area(); if (!CGRectIsNull(g) && !CGRectIsEmpty(g)) area = [self convertRect:g fromView:self.superview]; }
#endif
    if (area.size.width < 1 || area.size.height < 1) return;
    double w = area.size.width, h = area.size.height; if (w / h > 16.0 / 9.0) w = h * 16.0 / 9.0; else h = w * 9.0 / 16.0;
    CGRect r = CGRectMake(floor(CGRectGetMidX(area) - w / 2), floor(CGRectGetMidY(area) - h / 2), w, h);
#if TARGET_OS_IPHONE
    _web.transform = CGAffineTransformIdentity; _web.bounds = CGRectMake(0, 0, 1280, 720);   // 按 Switch 尺寸排版再缩放：页面视口宽 1280
    _web.center = CGPointMake(CGRectGetMidX(r), CGRectGetMidY(r)); _web.transform = CGAffineTransformMakeScale(w / 1280, h / 720);
#else
    _web.frame = r; _web.pageZoom = w / 1280;
#endif
}
#if TARGET_OS_IPHONE
- (void)layoutSubviews { [super layoutSubviews]; [self place]; }
- (UIView *)hitTest:(CGPoint)p withEvent:(UIEvent *)e { return _shown ? [super hitTest:p withEvent:e] : nil; }
#else
- (void)resizeSubviewsWithOldSize:(NSSize)s { [super resizeSubviewsWithOldSize:s]; [self place]; }
- (NSView *)hitTest:(NSPoint)p { return _shown ? [super hitTest:p] : nil; }
#endif

// 只给页面根目录里的文件
- (void)serve:(id<WKURLSchemeTask>)t {
    NSURL *u = t.request.URL; NSString *rel = [u.path stringByStandardizingPath];
    while ([rel hasPrefix:@"/"]) rel = [rel substringFromIndex:1];
    NSString *f = [_dir stringByAppendingPathComponent:rel]; NSData *d = nil;
    if (rel.length && ![rel containsString:@".."] && [f hasPrefix:_dir]) {
        d = [NSData dataWithContentsOfFile:f];
        // 往上跳出文档目录的相对 URL（暂停菜单的样式表 css/index.css 写 ../../img/ 指文档目录里的 img/）：Switch 在文档目录里找到，宿主也这样找
        if (!d && _top.length && ![rel hasPrefix:[_top stringByAppendingString:@"/"]])
            d = [NSData dataWithContentsOfFile:[[_dir stringByAppendingPathComponent:_top] stringByAppendingPathComponent:rel]];
    }
    NSHTTPURLResponse *r = [[NSHTTPURLResponse alloc] initWithURL:u statusCode:d ? 200 : 404 HTTPVersion:@"HTTP/1.1"
                                                     headerFields:@{@"Content-Type": mime(f.pathExtension), @"Content-Length": [NSString stringWithFormat:@"%lu", (unsigned long)d.length]}];
    if (!d) LOG("【红】离线网页：页面要的 %s 不在它的文档里", u.absoluteString.UTF8String);
    [t didReceiveResponse:r]; [t didReceiveData:d ?: [NSData data]]; [t didFinish];
}

// 结束：收起、停输入、交回（恰好一次）
- (void)finish:(uint32_t)reason url:(NSString *)url {
    if (_closed) return;
    int64_t ident = _ident; s2a_web_ended_cb cb = _ended;
    [self close];
    if (g_box == self) g_box = nil;
    LOG("离线网页：#%lld 结束，退出原因 %u%s%s", (long long)ident, reason, url.length ? "，最后 URL " : "", url.length ? url.UTF8String : "");
    if (cb) cb(ident, reason, url.length ? url.UTF8String : NULL);
}

- (void)webView:(WKWebView *)wv decidePolicyForNavigationAction:(WKNavigationAction *)a decisionHandler:(void (^)(WKNavigationActionPolicy))done {
    (void)wv; NSString *u = a.request.URL.absoluteString;
    if (_callback.length && [u hasPrefix:_callback]) {   // 跳到回调 URL = 结束，这个 URL 就是最后 URL
        done(WKNavigationActionPolicyCancel);
        [self finish:3 url:u];
        return;
    }
    NSString *s = a.request.URL.scheme.lowercaseString;
    if ([s isEqualToString:@"s2aweb"] || [s isEqualToString:@"about"] || [s isEqualToString:@"data"] || [s isEqualToString:@"blob"]) { done(WKNavigationActionPolicyAllow); return; }
    LOG("离线网页：页面要去 %s，不放行（离线页面只在自己的文档里）", u.UTF8String);
    done(WKNavigationActionPolicyCancel);
}
- (void)webView:(WKWebView *)wv didFinishNavigation:(WKNavigation *)n {
    (void)wv; (void)n; if (_loaded) return;
    _loaded = YES;
    for (NSString *m in _pending) [self deliver:m];
    [_pending removeAllObjects];
}
- (void)failed:(NSError *)e {
    if (_loaded || _closed) return;
    LOG("【红】离线网页：页面加载失败（%s），按窗口关闭交回", e.localizedDescription.UTF8String);
    [self finish:4 url:nil];
}
- (void)webView:(WKWebView *)wv didFailProvisionalNavigation:(WKNavigation *)n withError:(NSError *)e { (void)wv; (void)n; [self failed:e]; }
- (void)webView:(WKWebView *)wv didFailNavigation:(WKNavigation *)n withError:(NSError *)e { (void)wv; (void)n; [self failed:e]; }
- (void)webViewWebContentProcessDidTerminate:(WKWebView *)wv { (void)wv; LOG("【红】离线网页：页面进程没了，按窗口关闭交回"); [self finish:4 url:nil]; }

- (void)script:(WKScriptMessage *)m {
    if (_closed || ![m.body isKindOfClass:NSDictionary.class]) return;
    NSDictionary *b = m.body; NSString *k = b[@"k"];
    if ([k isEqualToString:@"msg"]) { if (_msg) _msg(_ident, [b[@"d"] description].UTF8String ?: ""); }
    else if ([k isEqualToString:@"back"] && _web.canGoBack) [_web goBack];   // B：返回上一页，首页按 B 结束（退出原因 1）
    else if ([k isEqualToString:@"back"]) [self finish:1 url:nil];
    else if ([k isEqualToString:@"end"]) [self finish:(uint32_t)[b[@"r"] intValue] url:nil];
    else if ([k isEqualToString:@"log"]) { static int n; if (n++ < 200) LOG("离线网页：页面 %s", [b[@"d"] description].UTF8String); }
}
- (void)deliver:(NSString *)m { [_web evaluateJavaScript:[NSString stringWithFormat:@"window.__dm&&__dm.recv(%@)", js_string(m)] completionHandler:nil]; }
- (void)send:(NSString *)m { if (_loaded) [self deliver:m]; else [_pending addObject:m]; }

// 显示期间的输入：60 Hz 读服务层送来的一号手柄，变了才送页面；显示那一刻按着的键松开前不算
- (void)poll {
    uint64_t b; int32_t a[4]; s2a_web_pad_peek(&b, a);
    _mask &= b; b &= ~_mask;
    for (int i = 0; i < 4; i++) if (abs(a[i]) < 32767 / 8) a[i] = 0;   // 摇杆静止区
    if (b == _lastB && a[0] == _lastAx0 && a[1] == _lastAx1 && a[2] == _lastAx2 && a[3] == _lastAx3) return;
    _lastB = b; _lastAx0 = a[0]; _lastAx1 = a[1]; _lastAx2 = a[2]; _lastAx3 = a[3];
    [_web evaluateJavaScript:[NSString stringWithFormat:@"window.__dm&&__dm.pad(%llu,%d,%d,%d,%d)", (unsigned long long)(b & 0xffff), a[0], a[1], a[2], a[3]] completionHandler:nil];
}
- (void)startInput {
    uint64_t b; int32_t a[4]; s2a_web_pad_peek(&b, a); _mask = b; _lastB = 0; _lastAx0 = _lastAx1 = _lastAx2 = _lastAx3 = 0;
    [_web evaluateJavaScript:@"window.__dm&&__dm.show()" completionHandler:nil];
    __weak S2AWebBox *me = self;
    _timer = [NSTimer timerWithTimeInterval:1.0 / 60 repeats:YES block:^(NSTimer *t) { (void)t; [me poll]; }];
    [NSRunLoop.mainRunLoop addTimer:_timer forMode:NSRunLoopCommonModes];
}
- (void)stopInput { [_timer invalidate]; _timer = nil; }
- (void)showPage {
    if (_closed || _shown) return;
    _shown = YES; [self setHiddenState:NO];
    // 页面真显示 = 游戏画面上已有内容，同首帧上屏：告诉加载模型，首启加载页收起（它压在根视图最上层、等首帧才淡出）。
    //   12-08 真机：条款页在游戏首帧之前打开，被首启加载页压住看不见、虚拟手柄也在加载页下面按不到；游戏等玩家确认、加载页等首帧，卡死
    s2a_load_first_frame(now_ns());
#if !TARGET_OS_IPHONE
    [self.window makeFirstResponder:_web];   // 焦点元素的 :focus 样式只在窗口焦点视图里生效（游戏的键盘监听照样收键）
#endif
    [self startInput];
}
- (void)close {
    _closed = YES; [self stopInput]; _shown = NO;
    [_web.configuration.userContentController removeScriptMessageHandlerForName:@"s2a"];
    [_web stopLoading]; _web.navigationDelegate = nil;
#if !TARGET_OS_IPHONE
    NSWindow *w = self.window;
    [self removeFromSuperview];
    if (w) [w makeFirstResponder:w.contentView];   // 键盘焦点还给游戏
#else
    [self removeFromSuperview];
#endif
}
@end

// 挂到游戏画面上：iOS 根视图里虚拟手柄之下；Mac 游戏窗口内容视图的最底层子视图（手柄示意浮层等仍在上面）。找不到 = 没有游戏画面
static BOOL attach(S2AWebBox *box) {
#if TARGET_OS_IPHONE
    UIView *root = s2a_ios_root_view ? s2a_ios_root_view() : nil;
    if (!root) return NO;
    box.frame = root.bounds;
    UIView *pad = nil;
    for (UIView *v in root.subviews) if ([NSStringFromClass(v.class) isEqualToString:@"S2AVPadView"]) { pad = v; break; }
    if (pad) [root insertSubview:box belowSubview:pad]; else [root addSubview:box];
#else
    NSView *content = nil;
    for (NSWindow *w in NSApp.windows) if ([w.contentView.layer isKindOfClass:CAMetalLayer.class]) { content = w.contentView; break; }
    if (!content) return NO;
    box.frame = content.bounds;
    [content addSubview:box positioned:NSWindowBelow relativeTo:nil];
#endif
    return YES;
}

static int web_open(int64_t ident, const char *json, s2a_web_msg_cb msg, s2a_web_ended_cb ended) {
#if TARGET_OS_IPHONE
    if (!s2a_ios_root_view) return 0;   // 没有 App 壳（单测探针）
#else
    if (!NSApp) return 0;
#endif
    NSData *d = [NSData dataWithBytes:json length:strlen(json)];
    NSDictionary *o = [NSJSONSerialization JSONObjectWithData:d options:0 error:nil];
    if (![o isKindOfClass:NSDictionary.class] || ![o[@"dir"] isKindOfClass:NSString.class] || ![o[@"path"] isKindOfClass:NSString.class]) { LOG("【红】离线网页：参数读不出（%s）", json); return 0; }
    NSString *dir = o[@"dir"], *path = o[@"path"], *cb = [o[@"callback"] isKindOfClass:NSString.class] ? o[@"callback"] : @"http://localhost/";
    BOOL hidden = [o[@"hidden"] boolValue]; unsigned delay = [o[@"repeat_delay"] unsignedIntValue], pulse = [o[@"repeat_pulse"] unsignedIntValue];
    dispatch_async(dispatch_get_main_queue(), ^{
        if (g_box) [g_box finish:2 url:nil];   // 同时只显示一页：旧的按游戏要求结束交回
        S2AWebBox *box = [[S2AWebBox alloc] initWithDir:dir callback:cb delay:delay ?: 30 pulse:pulse ?: 6];
        box.ident = ident; box.msg = msg; box.ended = ended;
        NSArray *parts = [path componentsSeparatedByString:@"/"]; if (parts.count > 1) box.top = parts[0];
        if (!attach(box)) { LOG("【红】离线网页：找不到游戏画面，按窗口关闭交回"); [box finish:4 url:nil]; return; }
        g_box = box;
        [box place];
        NSString *q = [path stringByAddingPercentEncodingWithAllowedCharacters:NSCharacterSet.URLFragmentAllowedCharacterSet];
        NSURL *url = [NSURL URLWithString:[@"s2aweb://doc/" stringByAppendingString:q ?: @""]];
        if (!url) { [box finish:4 url:nil]; return; }
        LOG("离线网页：#%lld 打开 %s（根 %s%s）", (long long)ident, path.UTF8String, dir.UTF8String, hidden ? "，开局隐藏" : "");
        [box.web loadRequest:[NSURLRequest requestWithURL:url]];
        if (!hidden) [box showPage];
    });
    return 1;
}
static void web_show(int64_t ident) {
    dispatch_async(dispatch_get_main_queue(), ^{ if (g_box && g_box.ident == ident) [g_box showPage]; });
}
static void web_send(int64_t ident, const char *utf8) {
    NSString *m = [NSString stringWithUTF8String:utf8 ?: ""] ?: @"";
    dispatch_async(dispatch_get_main_queue(), ^{ if (g_box && g_box.ident == ident && !g_box.closed) [g_box send:m]; });
}
static void web_close(int64_t ident) {   // 收起且不回调（服务层自己交回）
    dispatch_async(dispatch_get_main_queue(), ^{ if (g_box && g_box.ident == ident) { [g_box close]; g_box = nil; } });
}

static const s2a_web_page_ops k_ops = {web_open, web_show, web_send, web_close};
__attribute__((constructor)) static void provide_web_page(void) { s2a_web_page_provide(&k_ops); }
