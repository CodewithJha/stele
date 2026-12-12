/* SPDX-License-Identifier: Apache-2.0 */
(function () {
  var reduce = window.matchMedia('(prefers-reduced-motion: reduce)');
  var img = document.getElementById('loop');
  var btn = document.getElementById('loop-toggle');
  if (img && btn) {
    var playing = true;
    var set = function (on) {
      playing = on;
      img.src = on ? img.dataset.live : img.dataset.still;
      btn.textContent = on ? 'Pause' : 'Play';
      btn.setAttribute('aria-pressed', on ? 'false' : 'true');
      btn.setAttribute('aria-label', on ? 'Pause the recording' : 'Play the recording');
    };
    btn.addEventListener('click', function () { set(!playing); });
    if (reduce.matches) set(false);
  }

  var box = document.getElementById('video');
  var link = box && box.querySelector('.video-poster');
  if (link) {
    link.addEventListener('click', function (e) {
      e.preventDefault();
      var f = document.createElement('iframe');
      f.src = 'https://www.youtube-nocookie.com/embed/' + box.dataset.id + '?autoplay=1&rel=0';
      f.title = 'Stele demo video';
      f.allow = 'accelerometer; autoplay; encrypted-media; gyroscope; picture-in-picture; fullscreen';
      f.allowFullscreen = true;
      box.replaceChildren(f);
      f.focus();
    });
  }
})();
