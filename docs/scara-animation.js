import { nozzle, setup } from './scara-joints.js';
import { inverse, pathPoint, validateSetup } from './scara-kinematics.js';

const home = { shoulder: 0, elbow: 0, drop: 0 };
const ease = t => t * t * t * (10 + t * (6 * t - 15));

function interpolate(start, end, t) {
  const amount = ease(t);
  return {
    shoulder: start.shoulder + (end.shoulder - start.shoulder) * amount,
    elbow: start.elbow + (end.elbow - start.elbow) * amount,
    drop: start.drop + (end.drop - start.drop) * amount
  };
}

// Sampling any time reconstructs the entire state, including the poured batter.
// Durations are seconds. The pour and settling dwell follow the firmware.
export function createCycle() {
  const { pourDrop, spreadDrop } = validateSetup();
  const approach = { ...inverse(setup.center, nozzle), drop: 0 };
  const turn = { ...home, shoulder: approach.shoulder };
  const pour = { ...approach, drop: pourDrop };
  const centered = { ...inverse(setup.center), drop: pourDrop };
  const contact = { ...centered, drop: spreadDrop };
  const edge = { ...inverse(pathPoint(1)), drop: spreadDrop };
  const raised = { ...edge, drop: 0 };

  const stages = [];
  let duration = 0;
  function stage(label, seconds, sample) {
    stages.push({ label, start: duration, seconds, sample });
    duration += seconds;
  }

  stage('Home', 0.8, () => home);
  stage('Rotate shoulder', 1.3, t => interpolate(home, turn, t));
  stage('Align nozzle', 2.6, t => interpolate(turn, approach, t));
  stage('Lower carriage', 1.6, t => interpolate(approach, pour, t));
  const pourStart = duration;
  const pourSeconds = 5;
  stage('Dispense batter', pourSeconds, () => pour);
  stage('Center spreader', 1.2, t => interpolate(pour, centered, t));
  const lowerStart = duration;
  stage('Lower spreader', 0.9, t => interpolate(centered, contact, t));
  stage('Settle batter', 1.2, () => contact);
  const spreadStart = duration;
  const spreadSeconds = 6.5;
  stage('Spread outward', spreadSeconds, t => ({
    ...inverse(pathPoint(ease(t))), drop: spreadDrop
  }));
  stage('Finish perimeter', 3.8, t => ({
    ...inverse(pathPoint(1, ease(t))), drop: spreadDrop
  }));
  stage('Retract carriage', 1.7, t => interpolate(edge, raised, t));
  stage('Return home', 2.8, t => interpolate(raised, home, t));
  stage('Home · cycle complete', 0.5, () => home);

  function sample(seconds) {
    const time = Math.max(0, Math.min(seconds, duration));
    const phase = stages.findLast(item => time >= item.start);
    const progress = (start, length) => Math.max(0, Math.min(1, (time - start) / length));
    return {
      phase: phase.label,
      pose: phase.sample(progress(phase.start, phase.seconds)),
      pour: progress(pourStart, pourSeconds),
      press: ease(progress(lowerStart, 0.9)),
      spread: ease(progress(spreadStart, spreadSeconds))
    };
  }
  return { duration, sample };
}
