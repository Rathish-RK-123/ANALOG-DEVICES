export function connectPlayback(viewer, cycle, draw) {
  const panel = viewer.querySelector('.cycle-controls');
  const play = panel.querySelector('#cycle-play');
  const phase = panel.querySelector('#cycle-phase');
  const rate = panel.querySelector('#cycle-rate');
  const slider = panel.querySelector('#cycle-time');
  const clock = panel.querySelector('#cycle-clock');
  const reduced = matchMedia('(prefers-reduced-motion: reduce)');
  let playing = !reduced.matches;
  let visible = false;
  let previous = null;
  let time = 0;
  let frame;

  function show(seconds) {
    time = Math.min(seconds, cycle.duration);
    const state = cycle.sample(time);
    draw(state);
    if (phase.textContent !== state.phase) phase.textContent = state.phase;
    slider.value = time;
    clock.textContent = time.toFixed(1) + ' / ' + cycle.duration.toFixed(1) + ' s';
    slider.setAttribute('aria-valuetext', state.phase + ', ' + time.toFixed(1) + ' seconds');
  }

  function tick(now) {
    if (previous !== null) {
      const delta = (now - previous) / 1000;
      show(time + delta * Number(rate.value));
    }
    previous = now;
    if (time >= cycle.duration) setPlaying(false);
    else frame = requestAnimationFrame(tick);
  }

  function setPlaying(value) {
    playing = value;
    play.textContent = playing ? 'Pause' : 'Play';
    previous = null;
    cancelAnimationFrame(frame);
    if (playing && visible && !document.hidden) frame = requestAnimationFrame(tick);
  }

  slider.max = cycle.duration.toFixed(2);
  rate.addEventListener('change', () => { previous = null; });
  slider.addEventListener('input', () => {
    setPlaying(false);
    show(Number(slider.value));
  });
  play.addEventListener('click', () => {
    if (time >= cycle.duration) show(0);
    setPlaying(!playing);
  });
  panel.querySelector('#cycle-replay').addEventListener('click', () => {
    show(0);
    setPlaying(true);
  });
  panel.querySelector('#cycle-home').addEventListener('click', () => {
    setPlaying(false);
    show(0);
  });
  reduced.addEventListener('change', () => {
    if (reduced.matches) setPlaying(false);
  });
  document.addEventListener('visibilitychange', () => setPlaying(playing));
  new IntersectionObserver(([entry]) => {
    visible = entry.isIntersecting;
    setPlaying(playing);
  }).observe(viewer);

  panel.disabled = false;
  show(0);
  setPlaying(playing);
}
