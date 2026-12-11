/* =========================================================
   DakaGoaAudio site — interactions
   No dependencies, no network requests, no tracking.
   ========================================================= */
(function () {
  'use strict';

  var SKINS = ['uv-goa', 'steel', 'warm'];
  var skinCards = document.querySelectorAll('.skin-card');

  if (!skinCards.length) return;

  function setSkin (name) {
    try { document.documentElement.setAttribute('data-theme', name); } catch (e) {}
    try { localStorage.setItem('goasynth-skin', name); } catch (e) {}
  }

  var saved = null;
  try { saved = localStorage.getItem('goasynth-skin'); } catch (e) {}
  if (saved && SKINS.indexOf(saved) >= 0) {
    setSkin(saved);
  }

  for (var i = 0; i < skinCards.length; i++) {
    (function (card) {
      card.addEventListener('click', function () {
        var name = card.getAttribute('data-skin');
        if (!name) return;
        setSkin(name);
        for (var j = 0; j < skinCards.length; j++) {
          skinCards[j].classList.toggle('is-active', skinCards[j] === card);
        }
      });
      if (card.getAttribute('data-skin') === saved && SKINS.indexOf(saved) >= 0) {
        card.classList.add('is-active');
      }
    })(skinCards[i]);
  }

})();
