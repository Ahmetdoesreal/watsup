#pragma once

inline const char* kInjectedJs = R"JS((function(){
 if (window !== window.top) return;
 if (location.hostname !== 'web.whatsapp.com') return;
 if (window.__watsup) return;
 window.__watsup = true;

 var last = null;
 var badgeCount = null;
 var hasPositiveBadge = false;
 var badgeConfirmed = false;
 var domTimer = null;

 function send(n, src, forceLog) {
   if (n !== last || forceLog) {
     last = n;
     try { window.watsupReport(String(n) + ':' + src); } catch (e) {}
   }
 }

 function parseTitleCount() {
   var t = (document.title || '').replace(/^[\s\u200e\u200f\u202a-\u202e\u2066-\u2069]+/, '');
   var m = /^\((\d+)\)/.exec(t);
   return m ? (parseInt(m[1], 10) || 0) : 0;
 }

 function parseDomCount() {
   var paneTotal = 0;
   var pane = document.getElementById('pane-side');
   if (pane) {
     var badges = pane.querySelectorAll('span[aria-label]');
     for (var i = 0; i < badges.length; i++) {
       var al = (badges[i].getAttribute('aria-label') || '').trim();
       if (!al) continue;
       var m = /^(\d+)\s+(?:okunmam(?:\u0131|i)[\u015f\u015e]|unread)\b/i.exec(al);
       if (m) {
         paneTotal += (parseInt(m[1], 10) || 0);
       } else if (/^(?:okunmam(?:\u0131|i)[\u015f\u015e]|unread)(?:\s+sohbet|\s+chat)?$/i.test(al)) {
         paneTotal += 1;
       }
     }
   }
   var navMax = 0;
   var navEls = document.querySelectorAll('header [aria-label], nav [aria-label], [role="navigation"] [aria-label], button[aria-label], div[role="button"][aria-label]');
   for (var j = 0; j < navEls.length; j++) {
     var el = navEls[j];
     if ((pane && pane.contains(el)) || (el.closest && el.closest('#main'))) continue;
     var nal = (el.getAttribute('aria-label') || '').trim();
     if (!nal) continue;
     var nm = /(?:^|[\s,:(\-])(\d+)\s+(?:okunmam(?:\u0131|i)[\u015f\u015e]|unread)\b/i.exec(nal);
     if (nm) {
       var v = parseInt(nm[1], 10) || 0;
       if (v > navMax) navMax = v;
     }
   }
   return navMax > paneTotal ? navMax : paneTotal;
 }

 function evaluate(triggerSrc) {
   if (badgeCount !== null && badgeCount > 0) {
     send(badgeCount, 'badge', false);
     return;
   }
   var tc = parseTitleCount();
   if (tc > 0) {
     send(tc, 'title', false);
     return;
   }
   if (hasPositiveBadge && badgeCount === 0) {
     send(0, 'badge', false);
     return;
   }
   var dc = parseDomCount();
   if (dc > 0) {
     send(dc, 'dom', false);
     return;
   }
   send(0, triggerSrc || (badgeConfirmed ? 'badge' : 'init'), false);
 }

 function hookBadging() {
   var targets = [];
   if (typeof Navigator !== 'undefined' && Navigator.prototype) targets.push(Navigator.prototype);
   else if (typeof navigator !== 'undefined') targets.push(navigator);

   for (var i = 0; i < targets.length; i++) {
     var proto = targets[i];
     var origSet = proto.setAppBadge;
     var origClear = proto.clearAppBadge;
     try {
       Object.defineProperty(proto, 'setAppBadge', {
         configurable: true,
         writable: true,
         value: function(contents) {
           var n = (contents === undefined) ? 1 : (parseInt(contents, 10) || 0);
           if (n < 0) n = 0;
           badgeCount = n;
           if (n > 0) hasPositiveBadge = true;
           var firstConfirm = !badgeConfirmed;
           badgeConfirmed = true;
           send(n, 'badge', firstConfirm);
           try {
             if (origSet) {
               var r = origSet.apply(this, arguments);
               if (r && typeof r.catch === 'function') return r;
             }
           } catch (e) {}
           return Promise.resolve();
         }
       });
       Object.defineProperty(proto, 'clearAppBadge', {
         configurable: true,
         writable: true,
         value: function() {
           badgeCount = 0;
           var firstConfirm = !badgeConfirmed;
           badgeConfirmed = true;
           if (hasPositiveBadge) {
             send(0, 'badge', firstConfirm);
           } else {
             var dc = parseTitleCount() || parseDomCount();
             send(dc, dc > 0 ? 'dom' : 'badge', firstConfirm);
           }
           try {
             if (origClear) {
               var r = origClear.apply(this, arguments);
               if (r && typeof r.catch === 'function') return r;
             }
           } catch (e) {}
           return Promise.resolve();
         }
       });
     } catch (e) {}
   }
 }

 function scheduleEval() {
   if (domTimer) return;
   domTimer = setTimeout(function() {
     domTimer = null;
     evaluate('obs');
   }, 250);
 }

 hookBadging();

 function start() {
   evaluate('init');
   var root = document.documentElement || document.head;
   if (root) {
     new MutationObserver(scheduleEval).observe(root, {
       childList: true,
       characterData: true,
       subtree: true,
       attributes: true,
       attributeFilter: ['aria-label']
     });
   }
   setInterval(function() { evaluate('poll'); }, 4000);
 }

 if (document.readyState === 'loading') {
   document.addEventListener('DOMContentLoaded', start);
 } else {
   start();
 }
})();)JS";
