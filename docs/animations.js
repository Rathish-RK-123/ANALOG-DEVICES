"use strict";
const reduced = window.matchMedia("(prefers-reduced-motion: reduce)").matches;

function setupScene(root) {
  const stage = root.querySelector(".stage");
  let svg, playing = !reduced, speed = 1, time = 0, last = null;

  const button = (label, onClick) => {
    const b = document.createElement("button");
    b.type = "button";
    b.textContent = label;
    b.addEventListener("click", onClick);
    root.querySelector(".controls").appendChild(b);
    return b;
  };
  const play = button("", () => { playing = !playing; sync(); });
  button("Replay", () => { time = 0; playing = true; sync(); svg.setCurrentTime(0); });
  const slow = button("Slow motion", () => { speed = speed === 1 ? 0.35 : 1; sync(); });

  function sync() {
    play.textContent = playing ? "Pause" : "Play";
    slow.setAttribute("aria-pressed", speed !== 1);
  }
  function load(name) {
    stage.innerHTML = window.SCENES[name];
    svg = stage.querySelector("svg");
    svg.removeAttribute("width");
    svg.removeAttribute("height");
    svg.pauseAnimations();   // the clock below drives every frame
    time = reduced ? Number(root.dataset.still) : 0;
    svg.setCurrentTime(time);
  }
  function tick(now) {
    if (playing && last !== null) {
      time += Math.min(now - last, 100) / 1000 * speed;
      svg.setCurrentTime(time);
    }
    last = now;
    requestAnimationFrame(tick);
  }
  load(root.dataset.scene);
  sync();
  requestAnimationFrame(tick);
  root.querySelectorAll("input[name=tool]").forEach(r => r.addEventListener("change", () => load(r.value)));
}
document.querySelectorAll(".scene").forEach(setupScene);
document.getElementById("axes").addEventListener("change", e =>
  e.target.closest(".scene").classList.toggle("hide-axes", !e.target.checked));

// [folder, description, group, status]
const MODULES = [
  ["14_msdk_stepper_test", "SCARA firmware: IK spiral, pour cycle, X homing", "built", "Build successful · calibration required"],
  ["limit_switch_test", "Debounced limit switch bring-up", "built", "Build successful"],
  ["15_msdk_dosa_spiral", "Motion-locked spiral prototype", "built", "Experimental"],
  ["09_ble_led", "BLE LED control", "hardware", "Verified on hardware (original author)"],
  ["12_ble_dino_game", "BLE-controlled TFT game", "built", "Hardware verification pending"],
  ["relay", "Relay and motor experiments", "built", "Experimental"],
  ["spiral_motor", "Earlier spiral motion", "built", "Experimental"],
  ["loopback_SPI", "SPI loopback", "built", "Experimental"],
  ["blink_led", "LED blink", "hardware", "Verified on hardware (original author)"],
  ["02_button_input", "Button interrupt", "hardware", "Verified on hardware (original author)"],
  ["03_uart_shell", "UART command shell", "hardware", "Verified on hardware (original author)"],
  ["04_pwm_fade", "Software PWM fade", "hardware", "Verified on hardware (original author)"],
  ["11_tft_dino_game", "TFT Dino game", "hardware", "Verified on hardware (original author)"],
  ["05_adc_joystick", "ADC joystick", "other", "Paused"],
  ["13_single_axis_stepper", "Single TMC2209 axis", "other", "Hardware verification pending"],
  ["3motors_with_tft", "Three motors with TFT", "other", "Experimental"],
  ["circle", "Circle motion experiment", "other", "Does not compile"]
];
const REPO = "https://github.com/Rathish-RK-123/ANALOG-DEVICES/tree/main/";
const cards = document.querySelector(".cards"), filters = document.querySelector(".filters");

function show(group) {
  cards.innerHTML = MODULES.filter(m => group === "all" || m[2] === group).map(([dir, text, g, status]) =>
    `<article class="card"><h3><a href="${REPO}${dir}">${dir}</a></h3><p>${text}</p><span class="tag ${g}">${status}</span></article>`).join("");
  filters.querySelectorAll("button").forEach(b => b.setAttribute("aria-pressed", b.dataset.group === group));
}
[["all", "All"], ["hardware", "Verified on hardware"], ["built", "Build successful"], ["other", "Other"]].forEach(([group, label]) => {
  const b = document.createElement("button");
  b.type = "button";
  b.textContent = label;
  b.dataset.group = group;
  b.addEventListener("click", () => show(group));
  filters.appendChild(b);
});
show("all");
