import { axes, nozzle, recipe, setup, spreader } from './scara-joints.js';

// Positive rotation about +Y carries -X toward +Z. Use planar coordinates
// u = shoulderX - X and v = Z - shoulderZ, in mm. Angles are radians.
const upper = axes.shoulder - axes.elbow;
const tau = 2 * Math.PI;

export function forward({ shoulder, elbow, drop }, tool = spreader) {
  const angle = shoulder + elbow;
  const u = axes.elbow - tool.x;
  const v = tool.z - axes.z;
  return {
    u: upper * Math.cos(shoulder) + u * Math.cos(angle) - v * Math.sin(angle),
    v: upper * Math.sin(shoulder) + u * Math.sin(angle) + v * Math.cos(angle),
    height: tool.y - drop - setup.plateY
  };
}

function reach(tool) {
  const length = Math.hypot(axes.elbow - tool.x, tool.z - axes.z);
  return {
    length,
    inner: Math.abs(upper - length) + setup.reachMargin,
    outer: upper + length - setup.reachMargin
  };
}

export function inverse({ u, v }, tool = spreader) {
  const { length, inner, outer } = reach(tool);
  const distance = Math.hypot(u, v);
  if (!Number.isFinite(distance) || distance < inner || distance > outer) {
    throw new RangeError('Tool target outside the CAD workspace');
  }
  const cosine = (distance ** 2 - upper ** 2 - length ** 2) / (2 * upper * length);
  const bend = Math.acos(cosine);
  const offset = Math.atan2(tool.z - axes.z, axes.elbow - tool.x);
  return {
    shoulder: Math.atan2(v, u) - Math.atan2(length * Math.sin(bend), upper + length * cosine),
    elbow: bend - offset
  };
}

export function pathPoint(progress, edge = 0) {
  const angle = tau * (recipe.turns * progress + edge);
  const radius = recipe.radius * progress ** recipe.exponent;
  return {
    u: setup.center.u + radius * Math.cos(angle),
    v: setup.center.v + radius * Math.sin(angle)
  };
}

export function validateSetup() {
  const { inner, outer } = reach(spreader);
  const centerDistance = Math.hypot(setup.center.u, setup.center.v);
  const { radius, turns, exponent } = recipe;
  // Bound the entire disk, including points between frames. Keeping u positive
  // also keeps atan2 on one continuous branch throughout the sweep.
  if (![radius, turns, exponent].every(value => Number.isFinite(value) && value > 0)
      || centerDistance - radius < inner || centerDistance + radius > outer
      || radius >= setup.center.u || radius >= setup.plateRadius) {
    throw new RangeError('Spiral outside the supported CAD work area');
  }
  inverse(setup.center, nozzle);
  const pourDrop = nozzle.y - setup.plateY - setup.pourGap;
  const spreadDrop = spreader.y - setup.plateY - setup.film;
  // Lower face of carriage NAUO57 and top of column collar NAUO36.
  if (!(pourDrop > 0 && pourDrop < spreadDrop && spreadDrop < 1160.36 - 929.97)) {
    throw new RangeError('Insufficient carriage clearance');
  }
  return { pourDrop, spreadDrop };
}
